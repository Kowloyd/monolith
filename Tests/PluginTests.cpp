// MONOLITH — plugin-layer tests (JUCE processor + editor, no host needed).
// Covers what the DSP tests cannot: MIDI handling inside processBlock, the
// mixer and multi-out routing, the master limiter, state save/restore,
// host block sizes and sample rates, and headless editor life cycle.

#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>
#include <cstdio>
#include <functional>
#include <vector>

using namespace juce;
using IDs = MonolithProcessor::IDs;

static int gFailures = 0, gChecks = 0;

#define CHECK(cond, ...)                                                        \
    do {                                                                        \
        ++gChecks;                                                              \
        if (! (cond)) {                                                         \
            ++gFailures;                                                        \
            std::printf ("    FAIL %s:%d: %s — ", __FILE__, __LINE__, #cond);   \
            std::printf (__VA_ARGS__);                                          \
            std::printf ("\n");                                                 \
        }                                                                       \
    } while (0)

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

static void setParam (MonolithProcessor& p, const char* id, float plainValue)
{
    auto* param = p.apvts.getParameter (id);
    param->setValueNotifyingHost (param->convertTo0to1 (plainValue));
}

static float getParam (MonolithProcessor& p, const char* id)
{
    return p.apvts.getRawParameterValue (id)->load();
}

struct RenderStats
{
    double mainRms = 0.0, bus1Rms = 0.0;
    float  mainPeak = 0.0f;
    bool   finite = true;
};

// Renders 'seconds' of audio; 'midiAt' adds MIDI to the block starting at a given sample.
static RenderStats render (MonolithProcessor& p, double sr, int block, double seconds,
                      std::function<void (MidiBuffer&, int)> midiAt = {})
{
    const int totalCh = p.getTotalNumOutputChannels();
    AudioBuffer<float> buffer (totalCh, block);
    RenderStats r;
    double sumMain = 0.0, sumBus1 = 0.0;
    long n = 0;
    const int total = (int) (seconds * sr);

    for (int pos = 0; pos < total; pos += block)
    {
        MidiBuffer midi;
        if (midiAt) midiAt (midi, pos);
        buffer.clear();
        p.processBlock (buffer, midi);

        auto main = p.getBusBuffer (buffer, false, 0);
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < block; ++i)
            {
                const float v = main.getSample (c, i);
                r.finite = r.finite && std::isfinite (v);
                r.mainPeak = std::max (r.mainPeak, std::fabs (v));
                sumMain += (double) v * v;
            }

        if (p.getBusCount (false) > 1 && p.getBus (false, 1)->isEnabled())
        {
            auto bus1 = p.getBusBuffer (buffer, false, 1);
            for (int c = 0; c < bus1.getNumChannels(); ++c)
                for (int i = 0; i < block; ++i)
                    sumBus1 += (double) bus1.getSample (c, i) * bus1.getSample (c, i);
        }
        n += 2L * block;
    }
    r.mainRms = std::sqrt (sumMain / (double) n);
    r.bus1Rms = std::sqrt (sumBus1 / (double) n);
    return r;
}

static void prepare (MonolithProcessor& p, double sr, int block)
{
    p.setRateAndBufferSizeDetails (sr, block);
    p.prepareToPlay (sr, block);
}

static auto noteAtStart (int note, uint8 velocity)
{
    return [note, velocity] (MidiBuffer& m, int pos) { if (pos == 0) m.addEvent (MidiMessage::noteOn (1, note, velocity), 0); };
}

static double dB (double ratio) { return 20.0 * std::log10 (std::max (ratio, 1.0e-12)); }

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

static void testBusLayout()
{
    MonolithProcessor p;
    CHECK (p.getBusCount (false) == 4, "expected Main + 3 engine outputs, got %d", p.getBusCount (false));
    CHECK (p.getBus (false, 0)->isEnabled() && p.getChannelCountOfBus (false, 0) == 2, "main output must be enabled stereo");
    CHECK (p.getBusCount (true) == 0, "instrument must have no audio inputs");

    auto layout = p.getBusesLayout();
    for (int b = 1; b < 4; ++b)
        layout.outputBuses.getReference (b) = AudioChannelSet::stereo();
    CHECK (p.checkBusesLayoutSupported (layout), "all four stereo outputs enabled must be supported");
    layout.outputBuses.getReference (0) = AudioChannelSet::mono();
    CHECK (! p.checkBusesLayoutSupported (layout), "mono main output must be rejected");
}

static void testNoteProducesSound()
{
    MonolithProcessor p;
    prepare (p, 48000.0, 512);
    const auto silent = render (p, 48000.0, 512, 0.3);
    CHECK (silent.mainRms == 0.0, "no MIDI must mean silence, got rms %.8f", silent.mainRms);

    const auto played = render (p, 48000.0, 512, 1.0, noteAtStart (60, 110));
    CHECK (played.finite, "output must be finite");
    CHECK (played.mainRms > 1.0e-3, "a note on Engine One must be audible, rms %.6f", played.mainRms);
}

static void testMidiToSoundEvents()
{
    MonolithProcessor p;
    setParam (p, IDs::mode, 1.0f);   // MIDI TO: Sound Events
    setParam (p, IDs::e1On, 0.0f);   // Engine One off: anything audible comes from events
    prepare (p, 48000.0, 512);
    const auto r = render (p, 48000.0, 512, 1.5, noteAtStart (60, 120));
    CHECK (r.mainRms > 1.0e-3, "a note with MIDI TO = Sound Events must fire an event, rms %.6f", r.mainRms);
}

static void testEngineSwitchAndVolume()
{
    MonolithProcessor on, off, quieter;
    setParam (off, IDs::e1On, 0.0f);
    setParam (quieter, IDs::e1Volume, -12.0f);
    for (auto* p : { &on, &off, &quieter })
        prepare (*p, 48000.0, 512);

    // Soft note keeps the limiter out of play, so levels compare linearly.
    const auto a = render (on, 48000.0, 512, 1.0, noteAtStart (60, 40));
    const auto b = render (off, 48000.0, 512, 1.0, noteAtStart (60, 40));
    const auto c = render (quieter, 48000.0, 512, 1.0, noteAtStart (60, 40));

    CHECK (b.mainRms < a.mainRms * 1.0e-3, "Engine One OFF must silence it (on %.6f off %.8f)", a.mainRms, b.mainRms);
    const double diff = dB (c.mainRms / a.mainRms);
    CHECK (std::fabs (diff + 12.0) < 0.5, "Engine One volume -12 dB must lower it by 12 dB, got %.2f dB", diff);
}

static void testMultiOutRouting()
{
    MonolithProcessor p;
    auto layout = p.getBusesLayout();
    layout.outputBuses.getReference (1) = AudioChannelSet::stereo();
    CHECK (p.setBusesLayout (layout), "enabling the Engine One output must succeed");
    setParam (p, IDs::e1Output, 1.0f);   // Engine One -> its own output
    prepare (p, 48000.0, 512);

    const auto r = render (p, 48000.0, 512, 1.0, noteAtStart (60, 100));
    CHECK (r.bus1Rms > 1.0e-3, "Engine One must play on its own output, rms %.6f", r.bus1Rms);
    CHECK (r.mainRms < 1.0e-6, "Engine One must leave the main output, main rms %.8f", r.mainRms);

    // Same setting but the output is disabled in the host: falls back to main, nothing is lost.
    MonolithProcessor q;
    setParam (q, IDs::e1Output, 1.0f);
    prepare (q, 48000.0, 512);
    const auto s = render (q, 48000.0, 512, 1.0, noteAtStart (60, 100));
    CHECK (s.mainRms > 1.0e-3, "with its output disabled, Engine One must fall back to main, rms %.6f", s.mainRms);
}

static void testLimiterCeiling()
{
    MonolithProcessor p;
    setParam (p, IDs::gain, 6.0f);
    setParam (p, IDs::e1Volume, 6.0f);
    prepare (p, 48000.0, 256);
    const auto r = render (p, 48000.0, 256, 2.0, [] (MidiBuffer& m, int pos)
    {
        if (pos == 0)
            for (int n = 36; n < 68; ++n)
                m.addEvent (MidiMessage::noteOn (1, n, (uint8) 127), 0);
    });
    CHECK (r.finite, "output must be finite");
    CHECK (r.mainPeak <= 0.8913f + 1.0e-4f, "32 full-velocity notes at +12 dB must stay under -1 dBFS, peak %.4f", r.mainPeak);
    CHECK (p.getLatencySamples() > 0, "limiter look-ahead must be reported to the host as latency");
}

static void testStateRoundTrip()
{
    MonolithProcessor a;
    setParam (a, IDs::materialA, 5.0f);
    setParam (a, IDs::morph, 0.37f);
    setParam (a, IDs::e1Volume, -9.0f);
    setParam (a, IDs::e1Output, 1.0f);
    setParam (a, IDs::evLength, 7.5f);
    setParam (a, IDs::mode, 1.0f);

    MemoryBlock state;
    a.getStateInformation (state);

    MonolithProcessor b;
    b.setStateInformation (state.getData(), (int) state.getSize());
    bool same = true;
    for (auto* param : a.getParameters())
    {
        auto* ra = dynamic_cast<RangedAudioParameter*> (param);
        auto* rb = dynamic_cast<RangedAudioParameter*> (b.apvts.getParameter (ra->getParameterID()));
        if (rb == nullptr || std::fabs (ra->getValue() - rb->getValue()) > 1.0e-6f)
        {
            same = false;
            std::printf ("    mismatch: %s\n", ra->getParameterID().toRawUTF8());
        }
    }
    CHECK (same, "every parameter must survive save and restore");
    CHECK (std::fabs (getParam (b, IDs::evLength) - 7.5f) < 0.01f, "event length restored");
}

static void testSwitchSnapsForHosts()
{
    // pluginval writes arbitrary normalised values; after save/restore the host must read them back unchanged.
    MonolithProcessor a;
    auto* sw = a.apvts.getParameter (IDs::e1On);
    sw->setValueNotifyingHost (0.220705f);
    const float written = sw->getValue();
    MemoryBlock state;
    a.getStateInformation (state);
    MonolithProcessor b;
    b.setStateInformation (state.getData(), (int) state.getSize());
    const float restored = b.apvts.getParameter (IDs::e1On)->getValue();
    CHECK (written == 0.0f || written == 1.0f, "switch must snap to Off/On, got %.4f", (double) written);
    CHECK (std::fabs (written - restored) < 1.0e-4f, "switch value must survive restore (%.4f vs %.4f)", (double) written, (double) restored);
}

static void testEngineOneFilter()
{
    // Low-pass at 150 Hz with no key tracking must take most of a bright note away.
    MonolithProcessor open, filtered;
    setParam (filtered, IDs::e1FilterType, 2.0f);   // Low Pass 24
    setParam (filtered, IDs::e1Cutoff, 150.0f);
    setParam (filtered, IDs::e1KeyTrack, 0.0f);
    for (auto* p : { &open, &filtered }) prepare (*p, 48000.0, 512);
    const auto a = render (open, 48000.0, 512, 1.0, noteAtStart (84, 60));
    const auto b = render (filtered, 48000.0, 512, 1.0, noteAtStart (84, 60));
    const double cut = dB (b.mainRms / a.mainRms);
    CHECK (cut < -20.0, "a 150 Hz low-pass on a high note must remove most of it (%.1f dB)", cut);
    CHECK (b.finite, "filtered output must be finite");
}

static void testModWheelToVolume()
{
    // Slot 1: Mod Wheel -> E1 Volume, amount -1 (= -24 dB at full wheel).
    auto run = [] (int wheel)
    {
        MonolithProcessor p;
        setParam (p, MonolithProcessor::slotId (0, "source").toRawUTF8(), (float) monolith::ModSource::ModWheel);
        setParam (p, MonolithProcessor::slotId (0, "dest").toRawUTF8(),   (float) monolith::ModDest::E1Volume);
        setParam (p, MonolithProcessor::slotId (0, "amount").toRawUTF8(), -1.0f);
        prepare (p, 48000.0, 512);
        return render (p, 48000.0, 512, 1.0, [wheel] (MidiBuffer& m, int pos)
        {
            if (pos == 0)
            {
                m.addEvent (MidiMessage::controllerEvent (1, 1, wheel), 0);
                m.addEvent (MidiMessage::noteOn (1, 60, (uint8) 40), 0);
            }
        });
    };
    const auto down = run (0), up = run (127);
    const double diff = dB (up.mainRms / down.mainRms);
    CHECK (std::fabs (diff + 24.0) < 0.5, "full mod wheel routed to volume at -100 %% must lower Engine One 24 dB (%.2f dB)", diff);
}

static void testLfoSyncFollowsTempo()
{
    // LFO 1 synced to 1/4 at the default 120 BPM (no host) = 2 Hz: 4 cycles in 2 s.
    MonolithProcessor p;
    setParam (p, IDs::lfo1Sync, 5.0f);   // 1/4
    prepare (p, 48000.0, 64);
    AudioBuffer<float> buffer (p.getTotalNumOutputChannels(), 64);
    int rises = 0;
    float prev = 0.0f;
    for (int i = 0; i < 2 * 48000 / 64; ++i)
    {
        MidiBuffer midi;
        p.processBlock (buffer, midi);
        const float v = p.lfo1Out.load();
        if (prev < 0.0f && v >= 0.0f) ++rises;
        prev = v;
    }
    CHECK (rises >= 3 && rises <= 5, "1/4 sync at 120 BPM must give 2 Hz (%d rising crossings in 2 s, expected 4)", rises);
}

static void testModulationStressFinite()
{
    // Every slot routed, extreme amounts, fast LFOs, notes and controllers: output stays finite and limited.
    MonolithProcessor p;
    using monolith::ModSource; using monolith::ModDest;
    for (int i = 0; i < monolith::ModMatrix::kNumSlots; ++i)
    {
        setParam (p, MonolithProcessor::slotId (i, "source").toRawUTF8(), (float) (1 + i % ((int) ModSource::Count - 1)));
        setParam (p, MonolithProcessor::slotId (i, "dest").toRawUTF8(),   (float) (1 + (i * 3) % ((int) ModDest::Count - 1)));
        setParam (p, MonolithProcessor::slotId (i, "amount").toRawUTF8(), (i % 2 == 0) ? 1.0f : -1.0f);
    }
    setParam (p, IDs::e1FilterType, 7.0f);   // Ladder
    setParam (p, IDs::e1Resonance, 1.0f);
    setParam (p, IDs::e1Drive, 1.0f);
    setParam (p, IDs::lfo1Rate, 40.0f);
    setParam (p, IDs::lfo1Shape, 5.0f);      // S&H
    prepare (p, 44100.0, 333);
    const auto r = render (p, 44100.0, 333, 3.0, [] (MidiBuffer& m, int pos)
    {
        if (pos % 4662 == 0)
        {
            m.addEvent (MidiMessage::noteOn (1, 30 + (pos / 4662) % 60, (uint8) 127), 0);
            m.addEvent (MidiMessage::controllerEvent (1, 1, (pos / 333) % 128), 1);
            m.addEvent (MidiMessage::channelPressureChange (1, (pos / 111) % 128), 2);
        }
    });
    CHECK (r.finite && r.mainPeak <= 0.8914f, "heavy modulation must stay finite and under -1 dBFS (peak %.4f)", (double) r.mainPeak);
}

static void testCpuLoad()
{
    // 8 notes on Engine One (64 modes), ladder filter, 4 matrix slots, 512-sample blocks at 48 kHz.
    MonolithProcessor p;
    setParam (p, IDs::e1FilterType, 7.0f);
    for (int i = 0; i < 4; ++i)
    {
        setParam (p, MonolithProcessor::slotId (i, "source").toRawUTF8(), (float) (1 + i));
        setParam (p, MonolithProcessor::slotId (i, "dest").toRawUTF8(),   (float) (1 + i));
        setParam (p, MonolithProcessor::slotId (i, "amount").toRawUTF8(), 0.3f);
    }
    prepare (p, 48000.0, 512);
    const auto t0 = Time::getMillisecondCounterHiRes();
    const double seconds = 10.0;
    render (p, 48000.0, 512, seconds, [] (MidiBuffer& m, int pos)
    {
        if (pos == 0)
            for (int n = 0; n < 8; ++n) m.addEvent (MidiMessage::noteOn (1, 48 + n * 3, (uint8) 100), 0);
    });
    const double load = (Time::getMillisecondCounterHiRes() - t0) / 1000.0 / seconds * 100.0;
    std::printf ("    CPU: %.2f %% of one core\n", load);
    CHECK (load < 25.0, "8 voices + filter + modulation must use well under one core (%.2f %%)", load);
}

static void testSpectralFreezeInPlugin()
{

    // Engine One, spectral ON; FREEZE engaged 80 ms into a short metal hit keeps it sounding.
    auto tail = [] (bool freeze)
    {
        MonolithProcessor p;
        setParam (p, MonolithProcessor::specId (IDs::e1Spec, "on").toRawUTF8(), 1.0f);
        setParam (p, IDs::materialA, 4.0f);  // Wood: a few hundred ms, then gone
        setParam (p, IDs::damping, 2.0f);
        prepare (p, 48000.0, 512);
        const int latencyBefore = p.getLatencySamples();
        render (p, 48000.0, 512, 0.08, noteAtStart (72, 110));
        if (freeze)
            setParam (p, MonolithProcessor::specId (IDs::e1Spec, "freeze").toRawUTF8(), 1.0f);
        render (p, 48000.0, 512, 3.0);
        const auto last = render (p, 48000.0, 512, 1.0);
        return std::make_pair (last, latencyBefore == p.getLatencySamples());
    };
    const auto [frozen, latencySame] = tail (true);
    const auto [plain, unused] = tail (false);
    CHECK (frozen.mainRms > 1.0e-3 && frozen.mainRms > 100.0 * (plain.mainRms + 1.0e-9),
           "freeze must hold Engine One after the hit has died (%.5f vs %.8f)", frozen.mainRms, plain.mainRms);
    CHECK (frozen.finite && frozen.mainPeak <= 0.8914f, "frozen output must be finite and limited");
    CHECK (latencySame, "the spectral module must not change the latency reported to the host");
}

static void testEventsSpectralIsSeparate()
{
    // Spectral ON on Sound Events only: Engine One must stay exactly as with everything off.
    MonolithProcessor a, b;
    setParam (b, MonolithProcessor::specId (IDs::evSpec, "on").toRawUTF8(), 1.0f);
    setParam (b, MonolithProcessor::specId (IDs::evSpec, "shift").toRawUTF8(), 12.0f);
    for (auto* p : { &a, &b }) prepare (*p, 48000.0, 256);
    const auto ra = render (a, 48000.0, 256, 1.0, noteAtStart (60, 90));
    const auto rb = render (b, 48000.0, 256, 1.0, noteAtStart (60, 90));
    CHECK (std::fabs (ra.mainRms - rb.mainRms) < 1.0e-9, "the Events spectral module must not touch Engine One (%.9f vs %.9f)", ra.mainRms, rb.mainRms);
}

// ---------------------------------------------------------------------------
// Presets
// ---------------------------------------------------------------------------

static File testPresetFolder()
{
    auto f = File::getSpecialLocation (File::tempDirectory).getChildFile ("monolith_preset_test");
    f.deleteRecursively();
    return f;
}

static void testFactoryPresetsPlay()
{
    bool ok = true;
    for (int i = 0; i < PresetManager::numFactory(); ++i)
    {
        MonolithProcessor p;
        p.presets.loadFactory (i);
        prepare (p, 48000.0, 512);
        const auto r = render (p, 48000.0, 512, 1.5, noteAtStart (60, 110));
        const auto info = PresetManager::factoryInfo (i);
        if (! r.finite || r.mainPeak > 0.8914f || r.mainRms < 1.0e-4)
        {
            ok = false;
            std::printf ("    %s: finite %d peak %.3f rms %.6f\n", info.name.toRawUTF8(), (int) r.finite, (double) r.mainPeak, r.mainRms);
        }
        if (p.presets.currentName() != info.name)
        {
            ok = false;
            std::printf ("    %s: name not set\n", info.name.toRawUTF8());
        }
    }
    CHECK (ok, "every factory preset must load, sound, and stay under -1 dBFS");
}

static void testPatchPresetRoundTrip()
{
    const auto folder = testPresetFolder();
    MonolithProcessor a;
    a.presets.setUserFolder (folder);
    setParam (a, IDs::materialA, 6.0f);
    setParam (a, IDs::e1Cutoff, 1234.0f);
    setParam (a, MonolithProcessor::slotId (2, "amount").toRawUTF8(), -0.42f);
    setParam (a, MonolithProcessor::specId (IDs::evSpec, "shift").toRawUTF8(), 5.0f);
    CHECK (a.presets.save ("My Sound", "Tests", PresetScope::Patch, false).wasOk(), "saving a patch preset must succeed");
    CHECK (a.presets.save ("My Sound", "Tests", PresetScope::Patch, false).getErrorMessage() == "exists",
           "saving over an existing name must ask first");

    MonolithProcessor b;
    b.presets.setUserFolder (folder);
    setParam (b, IDs::e1Output, 1.0f);   // routing: must survive loading a sound
    setParam (b, IDs::materialA, 2.0f);
    int index = -1;
    for (int i = 0; i < b.presets.presets().size(); ++i)
        if (b.presets.presets()[i].name == "My Sound") index = i;
    CHECK (index >= PresetManager::numFactory() && b.presets.load (index), "the saved preset must be listed after the factory ones and load");
    CHECK (getParam (b, IDs::materialA) == 6.0f && std::fabs (getParam (b, IDs::e1Cutoff) - 1234.0f) < 0.5f
           && std::fabs (getParam (b, MonolithProcessor::slotId (2, "amount").toRawUTF8()) + 0.42f) < 1.0e-3f
           && std::fabs (getParam (b, MonolithProcessor::specId (IDs::evSpec, "shift").toRawUTF8()) - 5.0f) < 0.01f,
           "a patch preset must bring back every engine, the matrix and the spectral modules");
    CHECK (getParam (b, IDs::e1Output) == 1.0f, "a patch preset must not change the output routing");
    CHECK (b.presets.currentName() == "My Sound", "the loaded preset's name must be shown");
    folder.deleteRecursively();
}

static void testEngineScopePresets()
{
    const auto folder = testPresetFolder();
    MonolithProcessor a;
    a.presets.setUserFolder (folder);
    setParam (a, IDs::materialA, 8.0f);
    setParam (a, IDs::e1FilterType, 7.0f);
    CHECK (a.presets.save ("Only E1", "Tests", PresetScope::EngineOne, false).wasOk(), "saving an Engine One preset must succeed");

    MonolithProcessor b;
    setParam (b, IDs::evLength, 9.0f);
    setParam (b, IDs::lfo1Rate, 7.0f);
    setParam (b, IDs::e1Volume, -10.0f);
    setParam (b, IDs::position, 0.9f);   // Engine One parameter not changed in 'a': comes back to its default
    CHECK (b.presets.loadFile (a.presets.fileFor ("Only E1")), "the Engine One preset must load");
    CHECK (getParam (b, IDs::materialA) == 8.0f && getParam (b, IDs::e1FilterType) == 7.0f, "Engine One values must load");
    CHECK (std::fabs (getParam (b, IDs::position) - 0.3f) < 1.0e-4f, "Engine One values the preset holds at default must be reset");
    CHECK (std::fabs (getParam (b, IDs::evLength) - 9.0f) < 0.01f && std::fabs (getParam (b, IDs::lfo1Rate) - 7.0f) < 0.01f
           && std::fabs (getParam (b, IDs::e1Volume) + 10.0f) < 0.05f,
           "an Engine One preset must leave Sound Events, modulation and the mixer alone");
    folder.deleteRecursively();
}

static void testPresetTolerance()
{
    // A file from a newer version (unknown ID) and an older one (missing IDs).
    const auto folder = testPresetFolder();
    folder.createDirectory();
    const auto file = folder.getChildFile ("Odd.monolith");
    file.replaceWithText (R"(<MONOLITH_PRESET name="Odd" scope="events"><PARAM id="event.length" value="4.5"/><PARAM id="event.future" value="1"/></MONOLITH_PRESET>)");
    MonolithProcessor p;
    setParam (p, IDs::evTone, 0.9f);
    CHECK (p.presets.loadFile (file), "a preset with unknown parameters must still load");
    CHECK (std::fabs (getParam (p, IDs::evLength) - 4.5f) < 0.01f && std::fabs (getParam (p, IDs::evTone) - 0.5f) < 1.0e-4f,
           "known values load; missing ones in the scope go to their defaults");
    CHECK (! p.presets.loadFile (folder.getChildFile ("missing.monolith")), "a missing file must fail cleanly");
    folder.deleteRecursively();
}

static void testHostPrograms()
{
    MonolithProcessor p;
    CHECK (p.getNumPrograms() == PresetManager::numFactoryPatches() && p.getNumPrograms() > 5, "the host must see the factory patches as programs");
    CHECK (p.getProgramName (0) == "Init", "program 0 is Init");

    // Host re-sends the current program after restoring a project: nothing may change.
    p.setCurrentProgram (3);
    setParam (p, IDs::hardness, 0.11f);
    MemoryBlock state;
    p.getStateInformation (state);
    MonolithProcessor q;
    q.setStateInformation (state.getData(), (int) state.getSize());
    q.setCurrentProgram (q.getCurrentProgram());
    CHECK (q.getCurrentProgram() == 3 && std::fabs (getParam (q, IDs::hardness) - 0.11f) < 1.0e-4f,
           "restoring a project and re-selecting its program must keep the user's edits");
    CHECK (q.presets.currentName() == PresetManager::factoryInfo (PresetManager::factoryIndexOfProgram (3)).name,
           "the preset name must be saved with the project");
}

// ---------------------------------------------------------------------------
// MPE
// ---------------------------------------------------------------------------

static std::vector<float> captureLeft (MonolithProcessor& p, int block, double seconds, std::function<void (MidiBuffer&, int)> midiAt)
{
    const int total = (int) (seconds * 48000.0);
    AudioBuffer<float> buffer (p.getTotalNumOutputChannels(), block);
    std::vector<float> out;
    for (int pos = 0; pos < total; pos += block)
    {
        MidiBuffer midi;
        if (midiAt) midiAt (midi, pos);
        buffer.clear();
        p.processBlock (buffer, midi);
        out.insert (out.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + block);
    }
    return out;
}

static double toneDb (const std::vector<float>& x, size_t start, size_t len, double freq)
{
    const double w = 2.0 * MathConstants<double>::pi * freq / 48000.0, c = 2.0 * std::cos (w);
    double s1 = 0.0, s2 = 0.0;
    for (size_t i = 0; i < len; ++i)
    {
        const double win = 0.5 - 0.5 * std::cos (2.0 * MathConstants<double>::pi * (double) i / (double) (len - 1));
        const double s0 = x[start + i] * win + c * s1 - s2;
        s2 = s1; s1 = s0;
    }
    return 10.0 * std::log10 (std::max (1.0e-30, s1 * s1 + s2 * s2 - c * s1 * s2));
}

static void testMpeChannels()
{
    // Same key on channels 2 and 3; channel 2 bends up a fifth. Steel bar: fundamental = note frequency x material speed.
    auto run = [] (bool mpe)
    {
        MonolithProcessor p;
        setParam (p, IDs::materialB, 0.0f);   // Steel to Steel: no morph colour
        setParam (p, IDs::mpe, mpe ? 2.0f : 0.0f);   // +-48 member range
        prepare (p, 48000.0, 512);
        const int bendValue = 8192 + (int) std::lround (7.0 / 48.0 * 8192.0);
        return captureLeft (p, 512, 1.5, [bendValue] (MidiBuffer& m, int pos)
        {
            if (pos == 0)
            {
                m.addEvent (MidiMessage::noteOn (2, 57, (uint8) 110), 0);
                m.addEvent (MidiMessage::noteOn (3, 57, (uint8) 110), 1);
            }
            if (pos == 4608)
                m.addEvent (MidiMessage::pitchWheel (2, bendValue), 0);
        });
    };
    const double speed = monolith::matter::materialTable()[0].speed;
    const double root = 220.0 * speed, fifth = root * std::pow (2.0, 7.0 / 12.0), gap = root * std::pow (2.0, 3.5 / 12.0);
    const auto mpe = run (true), plain = run (false);
    const size_t start = 12000, len = 32768;
    const double mpeFifth = toneDb (mpe, start, len, fifth) - toneDb (mpe, start, len, gap);
    const double mpeRoot  = toneDb (mpe, start, len, root)  - toneDb (mpe, start, len, gap);
    const double plainFifth = toneDb (plain, start, len, fifth) - toneDb (plain, start, len, gap);
    CHECK (mpeFifth > 20.0 && mpeRoot > 20.0, "MPE: channel 2 must bend to the fifth while channel 3 stays (%.1f / %.1f dB)", mpeFifth, mpeRoot);
    CHECK (plainFifth < 10.0, "without MPE a channel bend is the ordinary +-2 st bend for every note (%.1f dB at the fifth)", plainFifth);
}

static void testTimbreSource()
{
    auto run = [] (int cc74)
    {
        MonolithProcessor p;
        setParam (p, MonolithProcessor::slotId (0, "source").toRawUTF8(), (float) monolith::ModSource::Timbre);
        setParam (p, MonolithProcessor::slotId (0, "dest").toRawUTF8(),   (float) monolith::ModDest::E1Volume);
        setParam (p, MonolithProcessor::slotId (0, "amount").toRawUTF8(), -1.0f);
        prepare (p, 48000.0, 512);
        return render (p, 48000.0, 512, 1.0, [cc74] (MidiBuffer& m, int pos)
        {
            if (pos == 0)
            {
                m.addEvent (MidiMessage::controllerEvent (1, 74, cc74), 0);
                m.addEvent (MidiMessage::noteOn (1, 60, (uint8) 40), 0);
            }
        });
    };
    const double diff = dB (run (127).mainRms / run (0).mainRms);
    CHECK (std::fabs (diff + 24.0) < 0.5, "CC74 (timbre) routed to volume at -100 %% must lower it 24 dB (%.2f dB)", diff);
}

// ---------------------------------------------------------------------------
// Engine One sources (Phase 3)
// ---------------------------------------------------------------------------

static void testEngineOneSources()
{
    const char* names[] = { "Matter", "Analog", "Analog > Body", "Layer" };
    for (int src = 0; src < 4; ++src)
    {
        MonolithProcessor p;
        setParam (p, IDs::e1Source, (float) src);
        prepare (p, 48000.0, 512);
        const auto held = render (p, 48000.0, 512, 1.0, [] (MidiBuffer& m, int pos)
        {
            if (pos == 0)
                for (int n : { 48, 55, 60, 64 }) m.addEvent (MidiMessage::noteOn (1, n, (uint8) 100), 0);
        });
        CHECK (held.finite && held.mainRms > 1.0e-3 && held.mainPeak <= 0.8914f,
               "source %s must play, finite and under -1 dBFS (rms %.4f peak %.3f)", names[src], held.mainRms, (double) held.mainPeak);
        render (p, 48000.0, 512, 0.1, [] (MidiBuffer& m, int pos)
        {
            if (pos == 0)
                for (int n : { 48, 55, 60, 64 }) m.addEvent (MidiMessage::noteOff (1, n), 0);
        });
        render (p, 48000.0, 512, 14.0);
        CHECK (p.activeVoices.load() == 0, "source %s: every voice must end after the notes (%d left)", names[src], p.activeVoices.load());
    }
}

static void testAnalogSectionResponds()
{
    // A closed analog filter must darken Engine One in Analog mode, and do nothing in Matter mode.
    auto level = [] (int source, float cutoff)
    {
        MonolithProcessor p;
        setParam (p, IDs::e1Source, (float) source);
        setParam (p, MonolithProcessor::anId ("cutoff").toRawUTF8(), cutoff);
        setParam (p, MonolithProcessor::anId ("envamount").toRawUTF8(), 0.0f);
        prepare (p, 48000.0, 512);
        return render (p, 48000.0, 512, 1.0, noteAtStart (72, 100)).mainRms;
    };
    const double analogCut = dB (level (1, 60.0f) / level (1, 16000.0f));
    const double matterCut = dB (level (0, 60.0f) / level (0, 16000.0f));
    CHECK (analogCut < -20.0, "the analog cutoff must shape the analog source (%.1f dB)", analogCut);
    CHECK (std::fabs (matterCut) < 0.01, "the analog cutoff must not touch MATTER (%.3f dB)", matterCut);
}

static void testSourceSwitchWhileHolding()
{
    // Switch the source while notes hold: no NaN, no stuck voices.
    MonolithProcessor p;
    setParam (p, IDs::e1Source, 2.0f);
    prepare (p, 48000.0, 256);
    const auto r = render (p, 48000.0, 256, 3.0, [&p] (MidiBuffer& m, int pos)
    {
        if (pos == 0) for (int n : { 40, 47, 52 }) m.addEvent (MidiMessage::noteOn (1, n, (uint8) 110), 0);
        if (pos % 12032 == 0 && pos > 0) setParam (p, IDs::e1Source, (float) ((pos / 12032) % 4));
        if (pos >= 120320 && pos < 120320 + 256) for (int n : { 40, 47, 52 }) m.addEvent (MidiMessage::noteOff (1, n), 0);
    });
    CHECK (r.finite && r.mainPeak <= 0.8914f, "switching sources while holding notes stays finite and limited");
    render (p, 48000.0, 256, 15.0);
    CHECK (p.activeVoices.load() == 0, "no voice may be left after switching sources (%d)", p.activeVoices.load());
}

static void testCpuAnalogBody()
{
    // 8 notes, ANALOG > BODY (8 analog voices exciting 8 MATTER bodies, 64 modes), poly-mod on.
    for (int source : { 1, 2 })
    {
        MonolithProcessor p;
        setParam (p, IDs::e1Source, (float) source);
        setParam (p, MonolithProcessor::anId ("osc1.pulse").toRawUTF8(), 1.0f);
        setParam (p, MonolithProcessor::anId ("pm.osc2.cutoff").toRawUTF8(), 0.3f);
        prepare (p, 48000.0, 512);
        const auto t0 = Time::getMillisecondCounterHiRes();
        render (p, 48000.0, 512, 10.0, [] (MidiBuffer& m, int pos)
        {
            if (pos == 0)
                for (int n = 0; n < 8; ++n) m.addEvent (MidiMessage::noteOn (1, 48 + n * 3, (uint8) 100), 0);
        });
        const double load = (Time::getMillisecondCounterHiRes() - t0) / 1000.0 / 10.0 * 100.0;
        std::printf ("    CPU %s: %.2f %% of one core\n", source == 1 ? "Analog" : "Analog > Body", load);
        CHECK (load < 40.0, "8 voices must stay well inside one core (%.2f %%)", load);
    }
}

// ---------------------------------------------------------------------------
// Sample Synth (Phase 4)
// ---------------------------------------------------------------------------

static File sampleTestFolder (const char* name)
{
    auto f = File::getSpecialLocation (File::tempDirectory).getChildFile ("monolith_samples").getChildFile (name);
    f.deleteRecursively();
    f.createDirectory();
    return f;
}

// Writes a test file; returns the exact float data that was written (after the format's quantisation).
static bool writeAudio (const File& file, AudioFormat& format, const AudioBuffer<float>& data, int bits, double rate = 48000.0)
{
    file.deleteFile();
    std::unique_ptr<OutputStream> out = std::make_unique<FileOutputStream> (file);
    auto writer = format.createWriterFor (out, AudioFormatWriterOptions{}.withSampleRate (rate)
                                                   .withNumChannels (data.getNumChannels()).withBitsPerSample (bits));
    if (writer == nullptr)
        return false;
    return writer->writeFromAudioSampleBuffer (data, 0, data.getNumSamples());
}

static AudioBuffer<float> testSignal (int channels, int length, uint64 seed)
{
    monolith::Pcg32 rng (seed);
    AudioBuffer<float> b (channels, length);
    for (int c = 0; c < channels; ++c)
        for (int i = 0; i < length; ++i)
            b.setSample (c, i, 0.6f * std::sin (0.013f * (float) i * (float) (c + 1)) + 0.2f * rng.nextBipolar());
    return b;
}

static void addZoneAndWait (MonolithProcessor& p, const File& file, int root = 60)
{
    auto zones = p.sampleZones();
    zones.appendChild (SampleLibrary::makeZone (file, 0, 127, root), nullptr);
    p.rebuildSampleSynth();
    p.sampleLibrary.waitUntilIdle (20000);
    AudioBuffer<float> b (p.getTotalNumOutputChannels(), 16);
    MidiBuffer none;
    p.processBlock (b, none);   // picks up the instrument
}

static void testSampleFormats()
{
    const auto folder = sampleTestFolder ("formats");
    MonolithProcessor p;
    WavAudioFormat wav;
    AiffAudioFormat aiff;
    FlacAudioFormat flac;
    struct Case { AudioFormat* fmt; const char* ext; int bits; int channels; double tolerance; };
    const Case cases[] = {
        { &wav, "wav", 16, 1, 1.0 / 32767.0 }, { &wav, "wav", 24, 2, 1.0 / 8388607.0 }, { &wav, "wav", 32, 2, 1.0e-7 },
        { &aiff, "aif", 24, 2, 1.0 / 8388607.0 }, { &flac, "flac", 16, 1, 1.0 / 32767.0 }, { &flac, "flac", 24, 2, 1.0 / 8388607.0 },
    };
    for (const auto& c : cases)
    {
        const auto src = testSignal (c.channels, 20000, 11);
        const auto file = folder.getChildFile (String (c.bits) + "bit_" + String (c.channels) + "ch." + c.ext);
        if (! writeAudio (file, *c.fmt, src, c.bits))
        {
            CHECK (false, "could not write %s", file.getFileName().toRawUTF8());
            continue;
        }
        String err;
        const auto data = p.sampleLibrary.readFile (file, err);
        bool ok = data != nullptr && data->length == 20000 && data->numChannels == c.channels;
        double worst = 0.0;
        for (int ch = 0; ok && ch < c.channels; ++ch)
            for (int i = 0; i < 20000; ++i)
                worst = std::max (worst, (double) std::fabs (data->channel (ch)[i] - src.getSample (ch, i)));
        CHECK (ok && worst <= c.tolerance * 1.01, "%s %d-bit %s: loads exactly (worst error %.2e)", c.ext, c.bits,
               c.channels == 1 ? "mono" : "stereo", worst);
    }
    folder.deleteRecursively();
}

static void testSampleEndToEnd()
{
    // MIDI TO Sample Synth, root note, instant attack: the plugin output is the file, one limiter look-ahead later.
    const auto folder = sampleTestFolder ("e2e");
    const auto src = testSignal (2, 24000, 5);
    WavAudioFormat wav;
    const auto file = folder.getChildFile ("source.wav");
    writeAudio (file, wav, src, 32);

    MonolithProcessor p;
    setParam (p, IDs::mode, 2.0f);   // MIDI TO: Sample Synth
    setParam (p, MonolithProcessor::ssId ("attack").toRawUTF8(), 0.0f);
    setParam (p, MonolithProcessor::ssId ("velocity").toRawUTF8(), 0.0f);
    prepare (p, 48000.0, 512);
    addZoneAndWait (p, file);
    const auto lat = p.getLatencySamples();
    AudioBuffer<float> buffer (p.getTotalNumOutputChannels(), 512);
    std::vector<float> outL, outR;
    for (int block = 0; block < 60; ++block)
    {
        MidiBuffer midi;
        if (block == 0) midi.addEvent (MidiMessage::noteOn (1, 60, (uint8) 100), 0);
        buffer.clear();
        p.processBlock (buffer, midi);
        outL.insert (outL.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + 512);
        outR.insert (outR.end(), buffer.getReadPointer (1), buffer.getReadPointer (1) + 512);
    }
    double worst = 0.0;
    for (int i = 0; i < 24000; ++i)
    {
        worst = std::max (worst, (double) std::fabs (outL[(size_t) (i + lat)] - src.getSample (0, i)));
        worst = std::max (worst, (double) std::fabs (outR[(size_t) (i + lat)] - src.getSample (1, i)));
    }
    CHECK (worst < 1.0e-5, "root-note playback through the whole plugin equals the file (worst %.2e)", worst);
    folder.deleteRecursively();
}

static void testSampleLoadDoesNotBlock()
{
    // A 60 s stereo file loads in the background while the audio keeps running on time.
    const auto folder = sampleTestFolder ("big");
    WavAudioFormat wav;
    const auto file = folder.getChildFile ("long.wav");
    writeAudio (file, wav, testSignal (2, 48000 * 60, 9), 24);

    MonolithProcessor p;
    setParam (p, IDs::mode, 3.0f);   // Engine One + Sample Synth
    prepare (p, 48000.0, 512);
    AudioBuffer<float> buffer (p.getTotalNumOutputChannels(), 512);
    p.sampleZones().appendChild (SampleLibrary::makeZone (file, 0, 127, 60), nullptr);
    p.rebuildSampleSynth();
    double worstMs = 0.0;
    int blocks = 0;
    const auto t0 = Time::getMillisecondCounterHiRes();
    while ((p.sampleLibrary.pendingJobs.load() > 0 || blocks < 20) && Time::getMillisecondCounterHiRes() - t0 < 20000.0)
    {
        MidiBuffer midi;
        if (blocks % 40 == 0) midi.addEvent (MidiMessage::noteOn (1, 48 + blocks % 24, (uint8) 90), 0);
        const auto b0 = Time::getMillisecondCounterHiRes();
        p.processBlock (buffer, midi);
        worstMs = std::max (worstMs, Time::getMillisecondCounterHiRes() - b0);
        ++blocks;
    }
    const double loadMs = Time::getMillisecondCounterHiRes() - t0;
    std::printf ("    loading took %.0f ms over %d audio blocks; slowest block %.2f ms (budget 10.7 ms)\n", loadMs, blocks, worstMs);
    CHECK (blocks > 20 && worstMs < 5.0, "audio blocks must stay fast while a long file loads (slowest %.2f ms)", worstMs);
    p.sampleLibrary.waitUntilIdle (5000);
    MidiBuffer midi;
    p.processBlock (buffer, midi);
    CHECK (p.sampler.currentInstrument() != nullptr && p.sampler.currentInstrument()->zones.size() == 1, "and then it plays");
    folder.deleteRecursively();
}

static void testSampleStateAndRelocation()
{
    const auto folderA = sampleTestFolder ("relocA"), folderB = sampleTestFolder ("relocB");
    WavAudioFormat wav;
    const auto file = folderA.getChildFile ("hit.wav");
    writeAudio (file, wav, testSignal (1, 9600, 21), 24);

    MemoryBlock state;
    {
        MonolithProcessor a;
        setParam (a, IDs::mode, 2.0f);
        prepare (a, 48000.0, 512);
        addZoneAndWait (a, file, 64);
        a.applySampleFixes();   // the loader learnt the file's hash
        a.getStateInformation (state);
        CHECK (SampleLibrary::hashFromString (a.sampleZones().getChild (0).getProperty ("hash").toString()) != 0,
               "the saved zone carries the content hash");
    }

    // 1. Same place: by path.
    {
        MonolithProcessor b;
        prepare (b, 48000.0, 512);
        b.setStateInformation (state.getData(), (int) state.getSize());
        b.sampleLibrary.waitUntilIdle (10000);
        const auto r = render (b, 48000.0, 512, 0.3, noteAtStart (64, 100));
        CHECK (r.mainRms > 1.0e-3, "a project reopens with its sample (by path)");
    }

    // 2. The file moved (and was renamed): found again by its hash in a library folder.
    const auto moved = folderB.getChildFile ("renamed_hit.wav");
    file.moveFileTo (moved);
    {
        MonolithProcessor c;
        c.sampleLibrary.setFolders ({ folderB }, false);
        prepare (c, 48000.0, 512);
        c.setStateInformation (state.getData(), (int) state.getSize());
        c.sampleLibrary.waitUntilIdle (20000);
        const auto r = render (c, 48000.0, 512, 0.3, noteAtStart (64, 100));
        c.applySampleFixes();
        CHECK (r.mainRms > 1.0e-3, "a moved and renamed sample is found by its content hash");
        CHECK (c.sampleZones().getChild (0).getProperty ("path").toString() == moved.getFullPathName(),
               "the zone then points at the new place");
    }

    // 3. Gone everywhere: the project still opens, nothing plays, the error says why.
    moved.deleteFile();
    {
        MonolithProcessor d;
        d.sampleLibrary.setFolders ({ folderB }, false);
        prepare (d, 48000.0, 512);
        d.setStateInformation (state.getData(), (int) state.getSize());
        d.sampleLibrary.waitUntilIdle (20000);
        const auto r = render (d, 48000.0, 512, 0.3, noteAtStart (64, 100));
        CHECK (r.finite && r.mainRms == 0.0 && d.sampleLibrary.lastError().contains ("not found"),
               "a missing sample is reported, not a crash");
    }
    folderA.deleteRecursively();
    folderB.deleteRecursively();
}

static void testSamplePresetsAndRouting()
{
    const auto folder = sampleTestFolder ("presets");
    WavAudioFormat wav;
    const auto file = folder.getChildFile ("pad.wav");
    writeAudio (file, wav, testSignal (2, 48000, 31), 24);
    const auto presetFolder = folder.getChildFile ("presets");

    MonolithProcessor a;
    a.presets.setUserFolder (presetFolder);
    prepare (a, 48000.0, 512);
    addZoneAndWait (a, file, 60);
    a.applySampleFixes();
    CHECK (a.presets.save ("My Sampler", "Tests", PresetScope::SampleSynth, false).wasOk(), "a Sample Synth preset saves");

    MonolithProcessor b;
    b.presets.setUserFolder (presetFolder);
    setParam (b, IDs::mode, 2.0f);
    prepare (b, 48000.0, 512);
    CHECK (b.presets.loadFile (b.presets.fileFor ("My Sampler")), "and loads");
    b.sampleLibrary.waitUntilIdle (10000);
    const auto r = render (b, 48000.0, 512, 0.5, noteAtStart (60, 100));
    CHECK (r.mainRms > 1.0e-3, "the preset brought its sample back");

    // A factory preset (no zones) leaves the loaded samples alone.
    b.presets.loadFactory (0);
    b.sampleLibrary.waitUntilIdle (2000);
    setParam (b, IDs::mode, 2.0f);
    const auto r2 = render (b, 48000.0, 512, 0.5, noteAtStart (60, 100));
    CHECK (r2.mainRms > 1.0e-3 && b.sampleZones().getNumChildren() == 1, "factory presets keep your samples");

    // Separate output: with its bus enabled, the Sample Synth leaves Main.
    MonolithProcessor c;
    auto layout = c.getBusesLayout();
    layout.outputBuses.getReference (MonolithProcessor::SampleSynthBus) = AudioChannelSet::stereo();
    c.setBusesLayout (layout);
    setParam (c, IDs::mode, 2.0f);
    setParam (c, IDs::ssOutput, 1.0f);
    prepare (c, 48000.0, 512);
    addZoneAndWait (c, file, 60);
    AudioBuffer<float> buffer (c.getTotalNumOutputChannels(), 512);
    double mainSum = 0.0, busSum = 0.0;
    for (int block = 0; block < 40; ++block)
    {
        MidiBuffer midi;
        if (block == 0) midi.addEvent (MidiMessage::noteOn (1, 60, (uint8) 100), 0);
        buffer.clear();
        c.processBlock (buffer, midi);
        auto main = c.getBusBuffer (buffer, false, 0);
        auto bus = c.getBusBuffer (buffer, false, MonolithProcessor::SampleSynthBus);
        mainSum += main.getRMSLevel (0, 0, 512);
        busSum += bus.getRMSLevel (0, 0, 512);
    }
    CHECK (busSum > 0.1 && mainSum < 1.0e-6, "Sample Synth Out carries it alone (bus %.3f, main %.6f)", busSum, mainSum);
    folder.deleteRecursively();
}

static void testGranularThroughPlugin()
{
    const auto folder = sampleTestFolder ("granular");
    WavAudioFormat wav;
    const auto file = folder.getChildFile ("texture.wav");
    writeAudio (file, wav, testSignal (2, 96000, 41), 24);
    MonolithProcessor p;
    setParam (p, IDs::mode, 2.0f);
    setParam (p, MonolithProcessor::ssId ("mode").toRawUTF8(), 1.0f);   // Granular
    setParam (p, MonolithProcessor::ssId ("grain.scan").toRawUTF8(), 0.5f);
    setParam (p, MonolithProcessor::ssId ("grain.reverse").toRawUTF8(), 0.3f);
    prepare (p, 48000.0, 512);
    addZoneAndWait (p, file, 60);
    const auto held = render (p, 48000.0, 512, 2.0, [] (MidiBuffer& m, int pos)
    {
        if (pos == 0) for (int n : { 48, 55, 60 }) m.addEvent (MidiMessage::noteOn (1, n, (uint8) 100), 0);
    });
    CHECK (held.finite && held.mainRms > 1.0e-3 && held.mainPeak <= 0.8914f,
           "granular mode plays through the plugin (rms %.4f, peak %.3f)", held.mainRms, (double) held.mainPeak);
    render (p, 48000.0, 512, 0.1, [] (MidiBuffer& m, int pos)
    {
        if (pos == 0) for (int n : { 48, 55, 60 }) m.addEvent (MidiMessage::noteOff (1, n), 0);
    });
    render (p, 48000.0, 512, 2.0);
    CHECK (p.activeVoices.load() == 0, "granular voices end after their release");
    folder.deleteRecursively();
}

static void testTransformThroughPlugin()
{
    const auto folder = sampleTestFolder ("transform");
    WavAudioFormat wav;
    const auto file = folder.getChildFile ("texture.wav");
    writeAudio (file, wav, testSignal (2, 96000, 43), 24);
    for (int mode = 2; mode <= 6; ++mode)   // Stretch, Scan, Scrub, Fold, Morph
    {
        MonolithProcessor p;
        setParam (p, IDs::mode, 2.0f);
        setParam (p, MonolithProcessor::ssId ("mode").toRawUTF8(), (float) mode);
        setParam (p, MonolithProcessor::ssId ("transform.speed").toRawUTF8(), 0.5f);
        setParam (p, MonolithProcessor::ssId ("transform.formant").toRawUTF8(), 4.0f);
        prepare (p, 48000.0, 512);
        addZoneAndWait (p, file, 60);
        const auto held = render (p, 48000.0, 512, 1.5, [mode, &p] (MidiBuffer& m, int pos)
        {
            if (pos == 0) for (int n : { 48, 55, 60 }) m.addEvent (MidiMessage::noteOn (1, n, (uint8) 100), 0);
            if (mode == 4)   // Scrub only sounds while the position moves
                setParam (p, MonolithProcessor::ssId ("transform.position").toRawUTF8(), 0.2f + 0.6f * (float) pos / 72000.0f);
        });
        const String name (monolith::sample::playModeName ((monolith::sample::PlayMode) mode));
        CHECK (held.finite && held.mainRms > 1.0e-3 && held.mainPeak <= 0.8914f,
               "%s plays through the plugin (rms %.4f, peak %.3f)", name.toRawUTF8(), held.mainRms, (double) held.mainPeak);
        render (p, 48000.0, 512, 0.1, [] (MidiBuffer& m, int pos)
        {
            if (pos == 0) for (int n : { 48, 55, 60 }) m.addEvent (MidiMessage::noteOff (1, n), 0);
        });
        render (p, 48000.0, 512, 2.0);
        CHECK (p.activeVoices.load() == 0, "%s voices end after their release", name.toRawUTF8());

        if (mode == 2)
        {
            MemoryBlock state;
            p.getStateInformation (state);
            MonolithProcessor q;
            q.setStateInformation (state.getData(), (int) state.getSize());
            const float speed = q.apvts.getRawParameterValue (MonolithProcessor::ssId ("transform.speed"))->load();
            const float qmode = q.apvts.getRawParameterValue (MonolithProcessor::ssId ("mode"))->load();
            CHECK (std::fabs (speed - 0.5f) < 1.0e-3f && (int) qmode == 2, "transform settings are saved with the project");
        }
    }
    folder.deleteRecursively();
}

static void testSuperSawThroughPlugin()
{
    // MIDI TO SuperSaw: the saws sound, Engine One does not get the note.
    {
        MonolithProcessor p;
        setParam (p, IDs::mode, 4.0f);
        prepare (p, 48000.0, 512);
        const auto r = render (p, 48000.0, 512, 1.0, noteAtStart (57, 110));
        CHECK (r.finite && r.mainRms > 1.0e-2 && r.mainPeak <= 0.8914f, "MIDI TO SuperSaw plays (rms %.4f, peak %.3f)", r.mainRms, (double) r.mainPeak);
        CHECK (p.superSawRms.load() > 1.0e-3f && p.engineOneRms.load() < 1.0e-6f, "only the SuperSaw sounds (saw %.4f, Engine One %.6f)",
               (double) p.superSawRms.load(), (double) p.engineOneRms.load());
        render (p, 48000.0, 512, 0.1, [] (MidiBuffer& m, int pos) { if (pos == 0) m.addEvent (MidiMessage::noteOff (1, 57), 0); });
        render (p, 48000.0, 512, 2.0);
        CHECK (p.activeVoices.load() == 0, "SuperSaw voices end after their release");
    }
    // All three engines at once.
    {
        MonolithProcessor p;
        setParam (p, IDs::mode, 6.0f);
        prepare (p, 48000.0, 512);
        render (p, 48000.0, 512, 0.5, noteAtStart (60, 110));
        CHECK (p.superSawRms.load() > 1.0e-3f && p.engineOneRms.load() > 1.0e-4f, "All Three Engines: Engine One and SuperSaw both play");
    }
    // Its own output.
    {
        MonolithProcessor c;
        auto layout = c.getBusesLayout();
        layout.outputBuses.getReference (MonolithProcessor::SuperSawBus) = AudioChannelSet::stereo();
        c.setBusesLayout (layout);
        setParam (c, IDs::mode, 4.0f);
        setParam (c, IDs::swOutput, 1.0f);
        prepare (c, 48000.0, 512);
        AudioBuffer<float> buffer (c.getTotalNumOutputChannels(), 512);
        double mainSum = 0.0, busSum = 0.0;
        for (int block = 0; block < 40; ++block)
        {
            MidiBuffer midi;
            if (block == 0) midi.addEvent (MidiMessage::noteOn (1, 60, (uint8) 100), 0);
            buffer.clear();
            c.processBlock (buffer, midi);
            mainSum += c.getBusBuffer (buffer, false, 0).getRMSLevel (0, 0, 512);
            busSum += c.getBusBuffer (buffer, false, MonolithProcessor::SuperSawBus).getRMSLevel (0, 0, 512);
        }
        CHECK (busSum > 0.1 && mainSum < 1.0e-6, "SuperSaw Out carries it alone (bus %.3f, main %.6f)", busSum, mainSum);
    }
    // Modulation: Mod Wheel -> Saw Volume at -100 % pulls the level down by 24 dB.
    {
        auto level = [] (bool modulated)
        {
            MonolithProcessor p;
            setParam (p, IDs::mode, 4.0f);
            if (modulated)
            {
                setParam (p, MonolithProcessor::slotId (0, "source").toRawUTF8(), 6.0f);   // Mod Wheel
                setParam (p, MonolithProcessor::slotId (0, "dest").toRawUTF8(), (float) monolith::ModDest::SawVolume);
                setParam (p, MonolithProcessor::slotId (0, "amount").toRawUTF8(), -1.0f);
            }
            prepare (p, 48000.0, 512);
            return render (p, 48000.0, 512, 1.0, [] (MidiBuffer& m, int pos)
            {
                if (pos == 0) { m.addEvent (MidiMessage::controllerEvent (1, 1, 127), 0); m.addEvent (MidiMessage::noteOn (1, 57, (uint8) 110), 1); }
            }).mainRms;
        };
        const double drop = dB (level (true) / level (false));
        CHECK (drop < -20.0 && drop > -28.0, "Mod Wheel -> Saw Volume -100 %% lowers it by about 24 dB (%.1f dB)", drop);
    }
    // Settings are saved with the project.
    {
        MonolithProcessor p;
        setParam (p, MonolithProcessor::swId ("density").toRawUTF8(), 3.5f);
        setParam (p, MonolithProcessor::swId ("config").toRawUTF8(), 5.0f);   // Custom
        auto t = p.sawCustom();
        t.setProperty ("o2", -0.75f, nullptr);
        p.sawCustomChanged();
        setParam (p, MonolithProcessor::swId ("voicemode").toRawUTF8(), 2.0f);
        setParam (p, IDs::swVolume, -9.0f);
        MemoryBlock state;
        p.getStateInformation (state);
        MonolithProcessor q;
        q.setStateInformation (state.getData(), (int) state.getSize());
        auto v = [&q] (const String& id) { return q.apvts.getRawParameterValue (id)->load(); };
        CHECK (std::fabs (v (MonolithProcessor::swId ("density")) - 3.5f) < 0.01f && (int) v (MonolithProcessor::swId ("voicemode")) == 2
                   && (int) v (MonolithProcessor::swId ("config")) == 5 && std::fabs (v (IDs::swVolume) + 9.0f) < 0.05f,
               "SuperSaw settings are saved with the project");
        CHECK (std::fabs (q.customTable().offset[2] + 0.75f) < 1.0e-5f, "the Custom table is saved with the project");

        // ... and with a SuperSaw preset.
        const auto file = File::getSpecialLocation (File::tempDirectory).getChildFile ("monolith_custom_test");
        file.deleteRecursively();
        q.presets.setUserFolder (file);
        CHECK (q.presets.save ("Custom Test", "Test", PresetScope::SuperSaw, true).wasOk(), "a SuperSaw preset saves");
        auto t2 = q.sawCustom();
        t2.setProperty ("o2", 0.3f, nullptr);
        q.sawCustomChanged();
        q.presets.refresh();
        bool loaded = false;
        for (int i = 0; i < q.presets.presets().size(); ++i)
            if (q.presets.presets()[i].name == "Custom Test") loaded = q.presets.load (i);
        CHECK (loaded && std::fabs (q.customTable().offset[2] + 0.75f) < 1.0e-5f, "loading it brings the Custom table back");
        file.deleteRecursively();
    }
    // A SuperSaw preset changes only the SuperSaw.
    {
        MonolithProcessor p;
        setParam (p, IDs::morph, 0.7f);
        setParam (p, MonolithProcessor::swId ("detune").toRawUTF8(), 0.9f);
        int index = -1;
        for (int i = 0; i < PresetManager::numFactory(); ++i)
            if (PresetManager::factoryInfo (i).scope == PresetScope::SuperSaw) { index = i; break; }
        CHECK (index >= 0 && p.presets.loadFactory (index), "a factory SuperSaw preset exists and loads");
        CHECK (std::fabs (p.apvts.getRawParameterValue (IDs::morph)->load() - 0.7f) < 1.0e-4f
                   && std::fabs (p.apvts.getRawParameterValue (MonolithProcessor::swId ("detune"))->load() - 0.9f) > 1.0e-3f,
               "it leaves Engine One alone and sets the SuperSaw");
    }
}

// Renders and returns the main output's left channel.
static std::vector<float> renderLeft (MonolithProcessor& p, double seconds, std::function<void (MidiBuffer&, int)> midiAt = {})
{
    AudioBuffer<float> buffer (p.getTotalNumOutputChannels(), 256);
    std::vector<float> out;
    for (int pos = 0; pos < (int) (seconds * 48000.0); pos += 256)
    {
        MidiBuffer midi;
        if (midiAt) midiAt (midi, pos);
        buffer.clear();
        p.processBlock (buffer, midi);
        out.insert (out.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + 256);
    }
    return out;
}

static void testPresetBanks()
{
    MonolithProcessor p;
    const auto folder = File::getSpecialLocation (File::tempDirectory).getChildFile ("monolith_banks_test");
    folder.deleteRecursively();
    p.presets.setUserFolder (folder);
    setParam (p, IDs::morph, 0.42f);
    CHECK (p.presets.save ("Rain Glass", "Textures", PresetScope::Patch, false, "Cinema").wasOk(), "a preset saves into a new bank");
    CHECK (p.presets.save ("Loose", "Misc", PresetScope::Patch, false).wasOk(), "and one into the User bank");
    CHECK (p.presets.save ("Nope", "Misc", PresetScope::Patch, false, "Factory").failed(), "the Factory bank is read-only");
    p.presets.refresh();
    const auto banks = p.presets.banks();
    CHECK (banks.contains ("Factory") && banks.contains ("User") && banks.contains ("Cinema"), "banks: Factory, User and the new folder");
    CHECK (p.presets.categories ("Cinema") == StringArray { "Textures" } && p.presets.categories().contains ("Metal"),
           "categories per bank, and across all banks");
    int index = -1;
    for (int i = 0; i < p.presets.presets().size(); ++i)
        if (p.presets.presets()[i].name == "Rain Glass") index = i;
    CHECK (index >= 0 && p.presets.presets()[index].bank == "Cinema", "the preset knows its bank");
    setParam (p, IDs::morph, 0.0f);
    CHECK (p.presets.load (index) && std::fabs (p.apvts.getRawParameterValue (IDs::morph)->load() - 0.42f) < 1.0e-3f, "and loads from it");
    folder.deleteRecursively();
}

static void testMidiRouter()
{
    // Split: Engine One below C4, SuperSaw from C4 up (MIDI TO: All Three Engines).
    {
        MonolithProcessor p;
        setParam (p, IDs::mode, 6.0f);
        setParam (p, MonolithProcessor::routeId (0, "hi").toRawUTF8(), 59.0f);
        setParam (p, MonolithProcessor::routeId (2, "lo").toRawUTF8(), 60.0f);
        prepare (p, 48000.0, 512);
        render (p, 48000.0, 512, 0.5, noteAtStart (48, 110));
        const float e1Low = p.engineOneRms.load(), swLow = p.superSawRms.load();
        render (p, 48000.0, 512, 0.1, [] (MidiBuffer& m, int pos) { if (pos == 0) m.addEvent (MidiMessage::allNotesOff (1), 0); });
        render (p, 48000.0, 512, 3.0);
        render (p, 48000.0, 512, 0.5, noteAtStart (72, 110));
        const float e1High = p.engineOneRms.load(), swHigh = p.superSawRms.load();
        CHECK (e1Low > 1.0e-4f && swLow < 1.0e-6f, "key split: C3 goes to Engine One only (E1 %.4f, saw %.6f)", (double) e1Low, (double) swLow);
        CHECK (swHigh > 1.0e-3f && e1High < 1.0e-4f, "key split: C5 goes to the SuperSaw only (saw %.4f, E1 %.6f)", (double) swHigh, (double) e1High);
    }
    // Channels: Engine One on channel 1, SuperSaw on channel 2.
    {
        MonolithProcessor p;
        setParam (p, IDs::mode, 5.0f);
        setParam (p, MonolithProcessor::routeId (0, "ch").toRawUTF8(), 1.0f);
        setParam (p, MonolithProcessor::routeId (2, "ch").toRawUTF8(), 2.0f);
        setParam (p, MonolithProcessor::swId ("aenv.release").toRawUTF8(), 0.02f);
        prepare (p, 48000.0, 512);
        render (p, 48000.0, 512, 0.5, [] (MidiBuffer& m, int pos) { if (pos == 0) m.addEvent (MidiMessage::noteOn (2, 60, (uint8) 110), 0); });
        CHECK (p.superSawRms.load() > 1.0e-3f && p.engineOneRms.load() < 1.0e-6f, "channel 2 reaches only the SuperSaw");
        // Both play note 60 (one per channel); the note-off on channel 2 must leave Engine One's note alone.
        render (p, 48000.0, 512, 0.3, [] (MidiBuffer& m, int pos) { if (pos == 0) m.addEvent (MidiMessage::noteOn (1, 60, (uint8) 110), 0); });
        render (p, 48000.0, 512, 0.5, [] (MidiBuffer& m, int pos) { if (pos == 0) m.addEvent (MidiMessage::noteOff (2, 60), 0); });
        CHECK (p.superSawRms.load() < 1.0e-5f && p.engineOneRms.load() > 1.0e-4f, "note-off on channel 2 ends only the SuperSaw note (saw %.6f, E1 %.4f)",
               (double) p.superSawRms.load(), (double) p.engineOneRms.load());
    }
}

static void testEventEngineLayers()
{
    // MIDI TO Sound Events + a SuperSaw layer: +12 st, 250 ms late, 500 ms long.
    MonolithProcessor p;
    setParam (p, IDs::mode, 1.0f);
    setParam (p, MonolithProcessor::evLayerId (2, "on").toRawUTF8(), 1.0f);
    setParam (p, MonolithProcessor::evLayerId (2, "note").toRawUTF8(), 12.0f);
    setParam (p, MonolithProcessor::evLayerId (2, "delay").toRawUTF8(), 0.25f);
    setParam (p, MonolithProcessor::evLayerId (2, "length").toRawUTF8(), 0.5f);
    setParam (p, MonolithProcessor::swId ("aenv.release").toRawUTF8(), 0.05f);
    prepare (p, 48000.0, 256);
    float during = 0.0f, pitch = -1.0f;
    for (int block = 0; block < (int) (2.0 * 48000 / 256); ++block)
    {
        render (p, 48000.0, 256, 256.0 / 48000.0, [block] (MidiBuffer& m, int) { if (block == 0) m.addEvent (MidiMessage::noteOn (1, 60, (uint8) 120), 0); });
        const double t = (block + 1) * 256.0 / 48000.0;
        if (t > 0.3 && t < 0.7) { during = std::max (during, p.superSawRms.load()); if (pitch < 0.0f) pitch = p.supersaw.currentPitch(); }
    }
    CHECK (during > 1.0e-3f, "the event plays a SuperSaw note (rms %.4f)", (double) during);
    CHECK (std::fabs (pitch - 72.0f) < 0.01f, "trigger C4 + 12 st = C5 on the SuperSaw (%.2f)", (double) pitch);
    CHECK (p.supersaw.activeVoiceCount() == 0, "the layer's note ends after its length");

    // Before the delay: silent.
    MonolithProcessor q;
    setParam (q, IDs::mode, 1.0f);
    setParam (q, MonolithProcessor::evLayerId (2, "on").toRawUTF8(), 1.0f);
    setParam (q, MonolithProcessor::evLayerId (2, "delay").toRawUTF8(), 0.25f);
    setParam (q, IDs::evVolume, -60.0f);   // the event's own layers out of the way
    prepare (q, 48000.0, 256);
    render (q, 48000.0, 256, 0.2, noteAtStart (60, 120));
    CHECK (q.supersaw.activeVoiceCount() == 0 && q.superSawRms.load() < 1.0e-6f, "nothing from the layer before its delay");

    // Fast retriggers with long notes, then all done: no stuck notes on any engine.
    MonolithProcessor r;
    setParam (r, IDs::mode, 1.0f);
    for (int e = 0; e < 3; ++e)
    {
        setParam (r, MonolithProcessor::evLayerId (e, "on").toRawUTF8(), 1.0f);
        setParam (r, MonolithProcessor::evLayerId (e, "length").toRawUTF8(), 0.8f);
    }
    setParam (r, MonolithProcessor::swId ("aenv.release").toRawUTF8(), 0.05f);
    setParam (r, MonolithProcessor::anId ("aenv.release").toRawUTF8(), 0.05f);
    prepare (r, 48000.0, 512);
    render (r, 48000.0, 512, 1.0, [] (MidiBuffer& m, int pos)
    {
        if (pos % 4096 == 0) m.addEvent (MidiMessage::noteOn (1, 60, (uint8) 100), 0);
    });
    render (r, 48000.0, 512, 8.0);
    CHECK (r.supersaw.activeVoiceCount() == 0 && r.sampler.activeVoiceCount() == 0, "retriggered layers leave no stuck notes (saw %d, samples %d)",
           r.supersaw.activeVoiceCount(), r.sampler.activeVoiceCount());
}

static void testMpeOnAllEngines()
{
    // MPE +-24: two notes on member channels; bending channel 2 by +2 st moves only that note.
    auto check = [] (const char* name, std::function<void (MonolithProcessor&)> setup)
    {
        MonolithProcessor p;
        setParam (p, IDs::mpe, 1.0f);
        setup (p);
        const int bend = 8192 + (int) std::lround (2.0 / 24.0 * 8192.0);
        const auto x = renderLeft (p, 1.5, [bend] (MidiBuffer& m, int pos)
        {
            if (pos == 0) { m.addEvent (MidiMessage::noteOn (2, 57, (uint8) 110), 0); m.addEvent (MidiMessage::noteOn (3, 64, (uint8) 110), 0); }
            if (pos == 24064) m.addEvent (MidiMessage::pitchWheel (2, bend), 0);
        });
        const size_t a = 36000, n = 32768;
        const double bent = toneDb (x, a, n, 220.0 * std::exp2 (2.0 / 12.0)), unbent = toneDb (x, a, n, 220.0), other = toneDb (x, a, n, 329.63);
        CHECK (bent - unbent > 20.0 && other - unbent > 20.0, "%s: MPE bend moves only its note (bent %.1f, old pitch %.1f, other note %.1f dB)",
               name, bent, unbent, other);
    };
    check ("SuperSaw", [] (MonolithProcessor& p)
    {
        setParam (p, IDs::mode, 4.0f);
        setParam (p, MonolithProcessor::swId ("density").toRawUTF8(), 1.0f);
        setParam (p, MonolithProcessor::swId ("drift").toRawUTF8(), 0.0f);
        prepare (p, 48000.0, 256);
    });
    const auto folder = sampleTestFolder ("mpe");
    WavAudioFormat wav;
    const auto file = folder.getChildFile ("sine220.wav");
    AudioBuffer<float> sine (1, 96000);
    for (int i = 0; i < 96000; ++i) sine.setSample (0, i, 0.5f * (float) std::sin (2.0 * M_PI * 220.0 * i / 48000.0));
    writeAudio (file, wav, sine, 24);
    check ("Sample Synth", [&file] (MonolithProcessor& p)
    {
        setParam (p, IDs::mode, 2.0f);
        prepare (p, 48000.0, 256);
        addZoneAndWait (p, file, 57);
    });
    folder.deleteRecursively();
}

static void testOldProjectLoads()
{
    // A v0.2 project: schema 1, no mixer parameters.
    const String xml = R"(<MONOLITH schemaVersion="1"><PARAM id="matter.morph" value="0.5"/><PARAM id="master.gain" value="-6"/><PARAM id="global.mode" value="1"/></MONOLITH>)";
    MemoryBlock state;
    if (auto e = parseXML (xml))
        AudioProcessor::copyXmlToBinary (*e, state);

    MonolithProcessor p;
    p.setStateInformation (state.getData(), (int) state.getSize());
    CHECK (std::fabs (getParam (p, IDs::morph) - 0.5f) < 1.0e-4f, "old morph value must load");
    CHECK (getParam (p, IDs::e1On) >= 0.5f && std::fabs (getParam (p, IDs::e1Volume)) < 1.0e-4f,
           "new mixer parameters must take their defaults when loading an old project");
    CHECK (getParam (p, IDs::e1FilterType) == 0.0f && getParam (p, MonolithProcessor::slotId (0, "source").toRawUTF8()) == 0.0f,
           "an old project must load with the filter off and the matrix empty (sounds as before)");
    CHECK (getParam (p, MonolithProcessor::specId (IDs::e1Spec, "on").toRawUTF8()) == 0.0f
           && getParam (p, MonolithProcessor::specId (IDs::evSpec, "on").toRawUTF8()) == 0.0f,
           "an old project must load with both spectral modules off");
    CHECK (getParam (p, IDs::e1Source) == 0.0f, "an old project must load with Engine One on MATTER");
}

static void testBlockSizesAndRates()
{
    bool ok = true;
    for (const double sr : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        MonolithProcessor p;
        prepare (p, sr, 256);
        // Host blocks smaller and larger than announced in prepareToPlay.
        for (const int block : { 1, 7, 64, 256, 513, 2048, 4096 })
        {
            const auto r = render (p, sr, block, 0.25, [] (MidiBuffer& m, int pos)
            {
                if (pos == 0) m.addEvent (MidiMessage::noteOn (1, 60, (uint8) 100), 0);
            });
            if (! r.finite || r.mainPeak > 0.8914f)
            {
                ok = false;
                std::printf ("    sr %.0f block %d: finite %d peak %.4f\n", sr, block, (int) r.finite, (double) r.mainPeak);
            }
        }
    }
    CHECK (ok, "every sample rate and host block size must render finite, limited audio");
}

static void testSampleAccurateMidi()
{
    // A note at sample 300 of a 512 block: nothing before it, sound after it.
    MonolithProcessor p;
    prepare (p, 48000.0, 512);
    AudioBuffer<float> buffer (p.getTotalNumOutputChannels(), 512);
    MidiBuffer midi;
    midi.addEvent (MidiMessage::noteOn (1, 72, (uint8) 127), 300);
    buffer.clear();
    p.processBlock (buffer, midi);

    // The master limiter delays everything by its look-ahead.
    const int lat = p.getLatencySamples();
    float before = 0.0f, after = 0.0f;
    for (int i = 0; i < 512; ++i)
    {
        const float v = std::fabs (buffer.getSample (0, i));
        if (i < 300 + lat) before = std::max (before, v);
        else after = std::max (after, v);
    }
    CHECK (before == 0.0f && after > 0.0f, "note must start exactly at its sample position (before %.6f after %.6f)", before, after);
}

static void testEditorLifecycle()
{
    MonolithProcessor p;
    prepare (p, 48000.0, 512);
    bool ok = true;
    for (int round = 0; round < 3 && ok; ++round)
    {
        std::unique_ptr<AudioProcessorEditor> editor (p.createEditor());
        auto* e = dynamic_cast<MonolithEditor*> (editor.get());
        ok = e != nullptr;
        if (! ok) break;
        for (int pg = 0; pg < (int) Page::Count; ++pg)
        {
            e->showPage ((Page) pg);
            e->updateIndicators();
        }
        e->openEdit (Page::EngineOne);
        e->openEdit (Page::Events);
        e->setSize (500, 300);
        e->setSize (1500, 900);
        (void) e->createComponentSnapshot (e->getLocalBounds());
    }
    CHECK (ok, "editor must open, switch pages, open EDIT, resize and close repeatedly");
}

int main()
{
    std::setvbuf (stdout, nullptr, _IONBF, 0);   // unbuffered: nothing is lost if a test crashes
    ScopedJuceInitialiser_GUI init;

    struct T { const char* name; std::function<void()> fn; };
    const std::vector<T> tests = {
        { "bus layout: Main + 3 engine outputs",          testBusLayout },
        { "MIDI note plays Engine One",                    testNoteProducesSound },
        { "MIDI TO = Sound Events fires events",           testMidiToSoundEvents },
        { "Engine One ON/OFF and volume",                  testEngineSwitchAndVolume },
        { "multi-out routing and fallback",                testMultiOutRouting },
        { "master limiter ceiling and latency",            testLimiterCeiling },
        { "state save and restore",                        testStateRoundTrip },
        { "ON switch snaps for hosts (pluginval)",       testSwitchSnapsForHosts },
        { "Engine One filter",                          testEngineOneFilter },
        { "matrix: mod wheel -> E1 volume (-24 dB)",    testModWheelToVolume },
        { "LFO sync follows tempo",                     testLfoSyncFollowsTempo },
        { "heavy modulation stays finite and limited",  testModulationStressFinite },
        { "CPU load (8 voices, ladder, 4 slots)",       testCpuLoad },
        { "spectral freeze holds Engine One",           testSpectralFreezeInPlugin },
        { "Events spectral module is separate",         testEventsSpectralIsSeparate },
        { "presets: every factory preset plays",       testFactoryPresetsPlay },
        { "presets: patch save / load round trip",      testPatchPresetRoundTrip },
        { "presets: Engine One scope",                  testEngineScopePresets },
        { "presets: unknown and missing values",        testPresetTolerance },
        { "presets: host programs and projects",        testHostPrograms },
        { "MPE: per-channel bend vs ordinary bend",     testMpeChannels },
        { "matrix: Timbre (CC74) source",               testTimbreSource },
        { "Engine One: all four sources play and end",  testEngineOneSources },
        { "Engine One: analog filter only on analog",   testAnalogSectionResponds },
        { "Engine One: source switch while holding",    testSourceSwitchWhileHolding },
        { "CPU: Analog and Analog > Body, 8 voices",   testCpuAnalogBody },
        { "Sample Synth: WAV / AIFF / FLAC, 16 / 24 / 32f",  testSampleFormats },
        { "Sample Synth: root note through the plugin",       testSampleEndToEnd },
        { "Sample Synth: loading never blocks audio",         testSampleLoadDoesNotBlock },
        { "Sample Synth: projects, moved files (hash)",       testSampleStateAndRelocation },
        { "Sample Synth: presets, outputs",                   testSamplePresetsAndRouting },
        { "Sample Synth: granular through the plugin",       testGranularThroughPlugin },
        { "Sample Synth: transform modes through the plugin", testTransformThroughPlugin },
        { "SuperSaw through the plugin",                     testSuperSawThroughPlugin },
        { "MIDI router: key split and channels",             testMidiRouter },
        { "presets: banks and categories",                   testPresetBanks },
        { "Sound Events: layers on the three engines",       testEventEngineLayers },
        { "MPE on the SuperSaw and the Sample Synth",        testMpeOnAllEngines },
        { "old v0.2 project loads",                        testOldProjectLoads },
        { "sample rates 44.1-192 kHz, blocks 1-4096",      testBlockSizesAndRates },
        { "sample-accurate MIDI",                          testSampleAccurateMidi },
        { "editor life cycle (headless)",                  testEditorLifecycle },
    };

    for (const auto& t : tests)
    {
        const int before = gFailures;
        t.fn();
        std::printf ("%s  %s\n", gFailures == before ? "PASS" : "FAIL", t.name);
    }
    std::printf ("\n%d checks, %d failures\n", gChecks, gFailures);
    return gFailures == 0 ? 0 : 1;
}
