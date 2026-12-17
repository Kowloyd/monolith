#include "SampleLibrary.h"

using namespace juce;
namespace ss = monolith::sample;

namespace
{
const Identifier kZone ("ZONE");

File monolithFolder() { return File::getSpecialLocation (File::userDocumentsDirectory).getChildFile ("MONOLITH"); }

int intProp (const ValueTree& t, const char* name, int fallback) { return (int) t.getProperty (name, fallback); }
float floatProp (const ValueTree& t, const char* name, float fallback) { return (float) (double) t.getProperty (name, fallback); }
} // namespace

SampleLibrary::SampleLibrary (ss::SampleEngine& e, ss::SampleEngine& a)
    : Thread ("MONOLITH sample loader"), engine (e), auditionEngine (a)
{
    formatManager.registerBasicFormats();   // WAV, AIFF, FLAC, Ogg (and the platform's own)
    folders.add (defaultFolder());
    const auto libFile = monolithFolder().getChildFile ("library.json");
    if (auto json = JSON::parse (libFile); json.isObject())
        if (auto* list = json.getProperty ("folders", var()).getArray())
        {
            folders.clear();
            for (const auto& f : *list)
                folders.addIfNotAlreadyThere (File (f.toString()));
        }
    loadTags();
    startThread (Thread::Priority::low);
}

SampleLibrary::~SampleLibrary()
{
    stopThread (4000);
    const ScopedLock sl (lock);
    for (auto* p : waitingSubmit) delete p;
}

File SampleLibrary::defaultFolder() { return monolithFolder().getChildFile ("Samples"); }

bool SampleLibrary::isAudioFile (const File& f)
{
    return f.hasFileExtension ("wav;wave;aif;aiff;aifc;flac;ogg");
}

// ============================================================================
// Files
// ============================================================================

std::shared_ptr<const ss::SampleData> SampleLibrary::readFile (const File& f, String& err)
{
    std::unique_ptr<AudioFormatReader> reader (formatManager.createReaderFor (f));
    if (reader == nullptr)
    {
        err = "Cannot read " + f.getFileName() + " (not a supported audio file).";
        return nullptr;
    }
    const auto length = reader->lengthInSamples;
    if (length <= 0 || length > (int64) 200'000'000)
    {
        err = f.getFileName() + ": empty or too long.";
        return nullptr;
    }
    const int channels = jlimit (1, 2, (int) reader->numChannels);
    AudioBuffer<float> buffer (channels, (int) length);
    // The reader converts 16 / 24-bit integers and 32-bit float alike to float.
    reader->read (&buffer, 0, (int) length, 0, true, channels > 1);
    return ss::SampleData::fromChannels (buffer.getArrayOfReadPointers(), channels, (int) length, reader->sampleRate,
                                         f.getFileNameWithoutExtension().toStdString(), f.getFullPathName().toStdString());
}

File SampleLibrary::relocate (const String& path, uint64 hash, int length)
{
    if (hash == 0)
        return {};
    Array<File> roots;
    {
        const ScopedLock sl (lock);
        roots = folders;
    }
    const File original (path);
    if (original.getParentDirectory().isDirectory())
        roots.addIfNotAlreadyThere (original.getParentDirectory());

    auto lengthOf = [this] (const File& f) -> int64
    {
        std::unique_ptr<AudioFormatReader> r (formatManager.createReaderFor (f));
        return r != nullptr ? r->lengthInSamples : -1;
    };
    auto matches = [&] (const File& f)
    {
        if (length > 0 && lengthOf (f) != length)
            return false;
        String err;
        auto d = readFile (f, err);
        return d != nullptr && d->hash == hash;
    };

    // Pass 1: the same file name anywhere in the folders. Pass 2: any file of the same length.
    for (int pass = 0; pass < 2; ++pass)
        for (const auto& root : roots)
        {
            if (! root.isDirectory())
                continue;
            int visited = 0;
            for (const auto& entry : RangedDirectoryIterator (root, true, "*", File::findFiles))
            {
                if (++visited > 50000 || threadShouldExit())
                    break;
                const auto f = entry.getFile();
                if (! isAudioFile (f) || f == original)
                    continue;
                if (pass == 0 && f.getFileName() != original.getFileName())
                    continue;
                if (matches (f))
                    return f;
            }
        }
    return {};
}

std::shared_ptr<const SampleLibrary::Entry> SampleLibrary::load (const String& path, uint64 hash, int length, String& resolved)
{
    resolved = path;
    {
        const ScopedLock sl (lock);
        if (hash != 0)
            if (auto it = cache.find (hash); it != cache.end())
                return it->second;
        if (auto it = pathToHash.find (path); it != pathToHash.end() && (hash == 0 || it->second == hash))
            if (auto c = cache.find (it->second); c != cache.end())
                return c->second;
    }

    String err;
    std::shared_ptr<const ss::SampleData> data;
    const File file (path);
    if (file.existsAsFile())
    {
        data = readFile (file, err);
        if (data != nullptr && hash != 0 && data->hash != hash)
        {
            // The file at that path changed: prefer the original recording if it is elsewhere.
            const auto moved = relocate (path, hash, length);
            if (moved != File())
            {
                data = readFile (moved, err);
                resolved = moved.getFullPathName();
            }
        }
    }
    else
    {
        const auto moved = relocate (path, hash, length);
        if (moved != File())
        {
            data = readFile (moved, err);
            resolved = moved.getFullPathName();
        }
        else
            err = "Sample not found: " + file.getFileName() + " (also searched the library folders by its content).";
    }
    if (data == nullptr)
    {
        const ScopedLock sl (lock);
        error = err;
        return nullptr;
    }

    auto entry = std::make_shared<Entry>();
    entry->data = data;
    entry->peakMin.assign (kOverview, 0.0f);
    entry->peakMax.assign (kOverview, 0.0f);
    for (int b = 0; b < kOverview; ++b)
    {
        const int s0 = (int) ((int64) b * data->length / kOverview), s1 = std::max (s0 + 1, (int) ((int64) (b + 1) * data->length / kOverview));
        float lo = 0.0f, hi = 0.0f;
        for (int c = 0; c < data->numChannels; ++c)
            for (int i = s0; i < std::min (s1, data->length); ++i)
            {
                lo = std::min (lo, data->channel (c)[i]);
                hi = std::max (hi, data->channel (c)[i]);
            }
        entry->peakMin[(size_t) b] = lo;
        entry->peakMax[(size_t) b] = hi;
    }

    const ScopedLock sl (lock);
    cache[data->hash] = entry;
    pathToHash[resolved] = data->hash;
    if (resolved != path || hash != data->hash)
        fixes.push_back ({ path, resolved, String (data->name), data->hash, data->length });
    return entry;
}

std::shared_ptr<const SampleLibrary::Entry> SampleLibrary::entryFor (uint64 hash) const
{
    const ScopedLock sl (lock);
    auto it = cache.find (hash);
    return it != cache.end() ? it->second : nullptr;
}

std::shared_ptr<const SampleLibrary::Entry> SampleLibrary::entryForPath (const String& path) const
{
    const ScopedLock sl (lock);
    if (auto it = pathToHash.find (path); it != pathToHash.end())
        if (auto c = cache.find (it->second); c != cache.end())
            return c->second;
    return nullptr;
}

std::vector<SampleLibrary::ZoneFix> SampleLibrary::takeFixes()
{
    const ScopedLock sl (lock);
    std::vector<ZoneFix> out;
    out.swap (fixes);
    return out;
}

void SampleLibrary::applyFixes (ValueTree& description, const std::vector<ZoneFix>& list)
{
    for (const auto& fix : list)
        for (auto zone : description)
            if (zone.hasType (kZone) && zone.getProperty ("path").toString() == fix.oldPath)
            {
                zone.setProperty ("path", fix.newPath, nullptr);
                zone.setProperty ("hash", hashToString (fix.hash), nullptr);
                zone.setProperty ("length", fix.length, nullptr);
                if (zone.getProperty ("name").toString().isEmpty())
                    zone.setProperty ("name", fix.name, nullptr);
            }
}

String SampleLibrary::lastError() const
{
    const ScopedLock sl (lock);
    return error;
}

// ============================================================================
// Folders, scanning, tags
// ============================================================================

Array<File> SampleLibrary::getFolders() const
{
    const ScopedLock sl (lock);
    return folders;
}

void SampleLibrary::setFolders (const Array<File>& f, bool persist)
{
    {
        const ScopedLock sl (lock);
        folders = f;
    }
    if (! persist)
        return;
    auto obj = std::make_unique<DynamicObject>();
    Array<var> list;
    for (const auto& folder : f) list.add (folder.getFullPathName());
    obj->setProperty ("folders", list);
    monolithFolder().createDirectory();
    monolithFolder().getChildFile ("library.json").replaceWithText (JSON::toString (var (obj.release())));
}

Array<File> SampleLibrary::scan (const String& filter) const
{
    Array<File> result;
    const auto roots = getFolders();
    const auto needle = filter.trim().toLowerCase();
    for (const auto& root : roots)
    {
        if (! root.isDirectory())
            continue;
        for (const auto& entry : RangedDirectoryIterator (root, true, "*", File::findFiles))
        {
            const auto f = entry.getFile();
            if (! isAudioFile (f))
                continue;
            if (needle.isNotEmpty() && ! f.getFileName().toLowerCase().contains (needle)
                && ! getTags (f).joinIntoString (" ").toLowerCase().contains (needle))
                continue;
            result.add (f);
            if (result.size() >= 5000)
                return result;
        }
    }
    return result;
}

File SampleLibrary::tagsFile() const { return monolithFolder().getChildFile ("sample_tags.json"); }

void SampleLibrary::loadTags()
{
    const auto json = JSON::parse (tagsFile());
    if (auto* obj = json.getDynamicObject())
        for (const auto& p : obj->getProperties())
            if (auto* arr = p.value.getArray())
            {
                StringArray t;
                for (const auto& v : *arr) t.add (v.toString());
                tags[p.name.toString()] = t;
            }
}

void SampleLibrary::saveTags() const
{
    auto obj = std::make_unique<DynamicObject>();
    for (const auto& [path, t] : tags)
    {
        Array<var> arr;
        for (const auto& s : t) arr.add (s);
        obj->setProperty (path, arr);
    }
    monolithFolder().createDirectory();
    tagsFile().replaceWithText (JSON::toString (var (obj.release())));
}

StringArray SampleLibrary::getTags (const File& f) const
{
    const ScopedLock sl (lock);
    auto it = tags.find (f.getFullPathName());
    return it != tags.end() ? it->second : StringArray();
}

void SampleLibrary::setTags (const File& f, const StringArray& t)
{
    {
        const ScopedLock sl (lock);
        if (t.isEmpty()) tags.erase (f.getFullPathName());
        else             tags[f.getFullPathName()] = t;
    }
    const ScopedLock sl (lock);
    saveTags();
}

// ============================================================================
// Instruments
// ============================================================================

ValueTree SampleLibrary::makeZone (const File& file, int keyLo, int keyHi, int root)
{
    ValueTree z (kZone);
    z.setProperty ("path", file.getFullPathName(), nullptr);
    z.setProperty ("name", file.getFileNameWithoutExtension(), nullptr);
    z.setProperty ("hash", hashToString (0), nullptr);
    z.setProperty ("length", 0, nullptr);
    z.setProperty ("keyLo", keyLo, nullptr);
    z.setProperty ("keyHi", keyHi, nullptr);
    z.setProperty ("velLo", 1, nullptr);
    z.setProperty ("velHi", 127, nullptr);
    z.setProperty ("root", root, nullptr);
    z.setProperty ("tune", 0.0, nullptr);
    z.setProperty ("gain", 0.0, nullptr);
    z.setProperty ("pan", 0.0, nullptr);
    z.setProperty ("start", 0, nullptr);
    z.setProperty ("end", -1, nullptr);
    z.setProperty ("loopStart", 0, nullptr);
    z.setProperty ("loopEnd", -1, nullptr);
    z.setProperty ("loop", 0, nullptr);
    z.setProperty ("crossfade", 0, nullptr);
    z.setProperty ("rr", 0, nullptr);
    return z;
}

ss::SampleInstrument* SampleLibrary::build (const ValueTree& description)
{
    auto* inst = new ss::SampleInstrument();
    for (const auto& zt : description)
    {
        if (! zt.hasType (kZone))
            continue;
        String resolved;
        const auto entry = load (zt.getProperty ("path").toString(), hashFromString (zt.getProperty ("hash").toString()),
                                 intProp (zt, "length", 0), resolved);
        if (entry == nullptr)
            continue;   // missing sample: the error is reported, the other zones still play
        ss::Zone z;
        z.sample = entry->data;
        z.keyLo = jlimit (0, 127, intProp (zt, "keyLo", 0));
        z.keyHi = jlimit (z.keyLo, 127, intProp (zt, "keyHi", 127));
        z.velLo = jlimit (1, 127, intProp (zt, "velLo", 1));
        z.velHi = jlimit (z.velLo, 127, intProp (zt, "velHi", 127));
        z.root = jlimit (0, 127, intProp (zt, "root", 60));
        z.tuneCents = floatProp (zt, "tune", 0.0f);
        z.gainDb = floatProp (zt, "gain", 0.0f);
        z.pan = floatProp (zt, "pan", 0.0f);
        z.start = jlimit (0, std::max (0, z.length() - 1), intProp (zt, "start", 0));
        z.end = intProp (zt, "end", -1);
        z.loopStart = intProp (zt, "loopStart", 0);
        z.loopEnd = intProp (zt, "loopEnd", -1);
        z.loop = (ss::LoopMode) jlimit (0, (int) ss::LoopMode::Count - 1, intProp (zt, "loop", 0));
        z.crossfade = std::max (0, intProp (zt, "crossfade", 0));
        z.rrGroup = jlimit (0, 15, intProp (zt, "rr", 0));
        inst->zones.push_back (z);
    }
    return inst;
}

void SampleLibrary::requestBuild (const ValueTree& description)
{
    const ScopedLock sl (lock);
    buildJobs.clearQuick();                      // only the newest description matters
    buildJobs.add (description.createCopy());   // a private copy: the loader never shares a ValueTree
    pendingJobs = 1;
    wake.signal();
}

void SampleLibrary::audition (const File& file)
{
    const ScopedLock sl (lock);
    auditionJobs.clearQuick();
    auditionJobs.add (file);
    wake.signal();
}

void SampleLibrary::stopAudition() { auditionRequest = 2; }

bool SampleLibrary::waitUntilIdle (int timeoutMs)
{
    const auto end = Time::getMillisecondCounter() + (uint32) timeoutMs;
    while (Time::getMillisecondCounter() < end)
    {
        {
            const ScopedLock sl (lock);
            if (buildJobs.isEmpty() && auditionJobs.isEmpty() && waitingSubmit.isEmpty() && ! busy.load())
                return true;
        }
        Thread::sleep (5);
    }
    return false;
}

void SampleLibrary::run()
{
    while (! threadShouldExit())
    {
        wake.wait (50);

        ValueTree job;
        File auditionFile;
        {
            const ScopedLock sl (lock);
            if (! buildJobs.isEmpty()) { job = buildJobs.getLast(); buildJobs.clearQuick(); busy = true; }
            if (! auditionJobs.isEmpty()) { auditionFile = auditionJobs.getLast(); auditionJobs.clearQuick(); busy = true; }
        }

        if (job.isValid())
        {
            auto* inst = build (job);
            const ScopedLock sl (lock);
            waitingSubmit.add (inst);
        }

        if (auditionFile != File())
        {
            String err;
            if (auto data = readFile (auditionFile, err))
            {
                auto* inst = new ss::SampleInstrument();
                ss::Zone z;
                z.sample = data;
                z.root = 60;
                inst->zones.push_back (z);
                if (auditionEngine.submit (inst))
                    auditionRequest = 1;
                else
                    delete inst;
            }
            else
            {
                const ScopedLock sl (lock);
                error = err;
            }
        }

        // Hand over (retrying while the engine's queue is full), then free what came back.
        {
            const ScopedLock sl (lock);
            while (! waitingSubmit.isEmpty() && engine.submit (waitingSubmit.getFirst()))
                waitingSubmit.remove (0);
            if (waitingSubmit.isEmpty() && buildJobs.isEmpty())
                pendingJobs = 0;
        }
        engine.collectGarbage();
        auditionEngine.collectGarbage();
        busy = false;
    }
}
