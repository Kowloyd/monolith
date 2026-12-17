// MONOLITH — render_cli
// Renders a MATTER demonstration directly from the DSP code (no JUCE, no host).
//
// usage: render_cli [matter.wav] [events.wav] [sampleRate]
//
// Sections:
//   1. the nine materials on a bar
//   2. steel through the five shapes
//   3. MATERIAL MORPH Glass -> Stone while striking
//   4. striker hardness from soft mallet to hard on a wooden plate

#include "monolith/core/Limiter.h"
#include "monolith/core/SoftClip.h"
#include "monolith/events/EventEngine.h"
#include "monolith/matter/MatterEngine.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

using namespace monolith;
using namespace monolith::matter;
using namespace monolith::events;

namespace
{

bool writeWav24 (const std::string& path, const std::vector<float>& l, const std::vector<float>& r, int sampleRate)
{
    FILE* f = std::fopen (path.c_str(), "wb");
    if (f == nullptr)
        return false;

    const uint32_t frames = (uint32_t) l.size();
    const uint16_t channels = 2, bits = 24;
    const uint32_t blockAlign = channels * bits / 8;
    const uint32_t dataBytes = frames * blockAlign;

    auto u32 = [f] (uint32_t v) { std::fputc ((int) (v & 0xff), f); std::fputc ((int) ((v >> 8) & 0xff), f); std::fputc ((int) ((v >> 16) & 0xff), f); std::fputc ((int) ((v >> 24) & 0xff), f); };
    auto u16 = [f] (uint16_t v) { std::fputc (v & 0xff, f); std::fputc ((v >> 8) & 0xff, f); };

    std::fwrite ("RIFF", 1, 4, f); u32 (36 + dataBytes);
    std::fwrite ("WAVE", 1, 4, f);
    std::fwrite ("fmt ", 1, 4, f); u32 (16); u16 (1); u16 (channels);
    u32 ((uint32_t) sampleRate); u32 ((uint32_t) sampleRate * blockAlign); u16 ((uint16_t) blockAlign); u16 (bits);
    std::fwrite ("data", 1, 4, f); u32 (dataBytes);

    for (uint32_t i = 0; i < frames; ++i)
        for (const float s : { l[i], r[i] })
        {
            const float c = s < -1.0f ? -1.0f : (s > 1.0f ? 1.0f : s);
            const int32_t v = (int32_t) (c * 8388607.0f);
            std::fputc (v & 0xff, f); std::fputc ((v >> 8) & 0xff, f); std::fputc ((v >> 16) & 0xff, f);
        }

    std::fclose (f);
    return true;
}

struct Timeline
{
    MatterEngine engine;
    std::vector<float> l, r;
    int sampleRate;
    int block = 256;

    void advance (double seconds)
    {
        const int n = (int) (seconds * sampleRate);
        const size_t start = l.size();
        l.resize (start + (size_t) n, 0.0f);
        r.resize (start + (size_t) n, 0.0f);
        for (int pos = 0; pos < n; pos += block)
        {
            const int len = std::min (block, n - pos);
            engine.process ({ l.data() + start + pos, r.data() + start + pos, len });
        }
    }
};

} // namespace

// Same master chain as the plugin: look-ahead limiter at -0.3 dBFS, then the safety clip.
static void masterChain (std::vector<float>& l, std::vector<float>& r, int sr)
{
    Limiter lim;
    lim.prepare ((float) sr);
    for (size_t pos = 0; pos < l.size(); pos += 512)
    {
        const int n = (int) std::min<size_t> (512, l.size() - pos);
        lim.process (l.data() + pos, r.data() + pos, n);
    }
    safetyClip (l.data(), (int) l.size());
    safetyClip (r.data(), (int) r.size());
}

// Sound Event demo: impacts, booms, and risers that land on a hit.
static bool renderEventsDemo (const std::string& path, int sr)
{
    EventEngine e;
    e.prepare ({ (double) sr, 512 });
    e.setGainDb (-3.0f);
    e.reset();

    std::vector<float> l, r;
    auto advance = [&] (double seconds)
    {
        const int n = (int) (seconds * sr);
        const size_t start = l.size();
        l.resize (start + (size_t) n, 0.0f);
        r.resize (start + (size_t) n, 0.0f);
        for (int pos = 0; pos < n; pos += 256)
            e.process ({ l.data() + start + pos, r.data() + start + pos, std::min (256, n - pos) });
    };

    GeneratorMacros m;

    // Impacts on three materials (each trigger varies).
    m.lengthSeconds = 2.5f; m.tail = 0.6f; m.tone = 0.55f; m.intensity = 0.8f; m.variation = 0.4f;
    e.setGenerator (GeneratorId::Impact);
    for (int mat : { (int) MaterialId::Metal, (int) MaterialId::Stone, (int) MaterialId::Glass })
    {
        m.material = mat;
        e.setMacros (m);
        e.trigger (0.0f, 1.0f);
        advance (2.6);
    }
    advance (1.0);

    // Booms: deep and deeper.
    e.setGenerator (GeneratorId::Boom);
    m.lengthSeconds = 3.0f; m.tail = 0.5f; m.tone = 0.4f;
    e.setMacros (m);
    e.trigger (0.0f, 1.0f);   advance (3.4);
    e.trigger (-5.0f, 1.0f);  advance (4.0);

    // Riser (4 s) landing on an impact.
    m.lengthSeconds = 4.0f; m.tone = 0.6f; m.tail = 0.5f;
    e.setGenerator (GeneratorId::Riser);
    e.setMacros (m);
    e.trigger (0.0f, 0.9f);
    advance (4.0);
    m.lengthSeconds = 3.0f; m.material = (int) MaterialId::Metal; m.tail = 0.8f;
    e.setGenerator (GeneratorId::Impact);
    e.setMacros (m);
    e.trigger (0.0f, 1.0f);
    advance (4.0);

    // Short riser landing on a boom.
    m.lengthSeconds = 2.0f; m.tone = 0.7f;
    e.setGenerator (GeneratorId::Riser);
    e.setMacros (m);
    e.trigger (5.0f, 0.9f);
    advance (2.0);
    m.lengthSeconds = 3.5f;
    e.setGenerator (GeneratorId::Boom);
    e.setMacros (m);
    e.trigger (0.0f, 1.0f);
    advance (5.0);

    masterChain (l, r, sr);
    if (! writeWav24 (path, l, r, sr))
        return false;

    float peak = 0.0f;
    for (size_t i = 0; i < l.size(); ++i)
        peak = std::max (peak, std::max (std::fabs (l[i]), std::fabs (r[i])));
    std::printf ("wrote %s: %.1f s, %d Hz, peak %.3f\n", path.c_str(), (double) l.size() / sr, sr, (double) peak);
    return true;
}

int main (int argc, char** argv)
{
    const std::string path = argc > 1 ? argv[1] : "matter_demo.wav";
    const std::string eventsPath = argc > 2 ? argv[2] : "events_demo.wav";
    const int sr = argc > 3 ? std::atoi (argv[3]) : 48000;

    Timeline t;
    t.sampleRate = sr;
    t.engine.prepare ({ (double) sr, 512 });

    MatterParams p;
    p.gainDb = -3.0f;
    p.width = 0.7f;
    p.numModes = 96;
    p.releaseMute = 0.0f;

    // 1. Nine materials, same bar, same strike.
    p.shape = (int) ShapeId::Bar;
    p.hardness = 0.7f;
    p.position = 0.27f;
    for (int m = 0; m < kNumMaterials; ++m)
    {
        p.materialA = p.materialB = m;
        p.morph = 0.0f;
        t.engine.setParams (p);
        t.engine.noteOn (55, 0.85f);
        t.advance (1.2);
        t.engine.noteOff (55);
    }
    t.advance (1.5);

    // 2. Steel through five shapes.
    p.materialA = p.materialB = (int) MaterialId::Steel;
    for (int s = 0; s < kNumShapes; ++s)
    {
        p.shape = s;
        t.engine.setParams (p);
        t.engine.noteOn (45, 0.8f);
        t.advance (1.6);
        t.engine.noteOff (45);
    }
    t.advance (2.0);

    // 3. Material morph Glass -> Stone, striking every 0.4 s.
    p.shape = (int) ShapeId::Plate;
    p.materialA = (int) MaterialId::Glass;
    p.materialB = (int) MaterialId::Stone;
    p.hardness = 0.8f;
    for (int i = 0; i <= 12; ++i)
    {
        p.morph = (float) i / 12.0f;
        t.engine.setParams (p);
        t.engine.noteOn (i % 2 == 0 ? 62 : 69, 0.75f);
        t.advance (0.4);
    }
    t.advance (1.5);

    // 4. Hardness: soft mallet to hard striker on a wooden plate.
    p.materialA = p.materialB = (int) MaterialId::Wood;
    p.morph = 0.0f;
    for (int i = 0; i <= 8; ++i)
    {
        p.hardness = (float) i / 8.0f;
        t.engine.setParams (p);
        t.engine.noteOn (50, 0.9f);
        t.advance (0.45);
    }
    t.advance (1.5);

    masterChain (t.l, t.r, sr);

    if (! writeWav24 (path, t.l, t.r, sr))
    {
        std::fprintf (stderr, "could not write %s\n", path.c_str());
        return 1;
    }

    float peak = 0.0f;
    for (size_t i = 0; i < t.l.size(); ++i)
        peak = std::max (peak, std::max (std::fabs (t.l[i]), std::fabs (t.r[i])));
    std::printf ("wrote %s: %.1f s, %d Hz, peak %.3f\n", path.c_str(), (double) t.l.size() / sr, sr, (double) peak);

    return renderEventsDemo (eventsPath, sr) ? 0 : 1;
}
