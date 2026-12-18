#include "SampleSynthPage.h"

#include "MonolithLookAndFeel.h"

using namespace juce;
using IDs = MonolithProcessor::IDs;

namespace
{
struct Marker { const char* prop; const char* label; };
constexpr Marker kMarkers[] = { { "start", "S" }, { "end", "E" }, { "loopStart", "L" }, { "loopEnd", "L" } };

const Rectangle<int> kWave (316, 32, 644, 108);

String noteName (double v) { return MidiMessage::getMidiNoteName (roundToInt (v), true, true, 3); }

void rule (Graphics& g, float x0, float x1, float y)
{
    g.setColour (Palette::aluminium.withAlpha (0.25f));
    g.drawLine (x0, y, x1, y, 1.0f);
}
} // namespace

// ============================================================================
// WaveformView
// ============================================================================

WaveformView::WaveformView (MonolithProcessor& p) : processor (p) {}

void WaveformView::setZone (const ValueTree& z)
{
    zone = z;
    repaint();
}

int WaveformView::lengthOf() const
{
    if (! zone.isValid())
        return 0;
    if (auto e = processor.sampleLibrary.entryForPath (zone.getProperty ("path").toString()))
        return e->data->length;
    return (int) zone.getProperty ("length", 0);
}

float WaveformView::xOf (int sample) const
{
    const int len = std::max (1, lengthOf());
    return (float) getWidth() * (float) sample / (float) len;
}

int WaveformView::sampleAt (float x) const
{
    return jlimit (0, lengthOf(), roundToInt ((double) x / std::max (1, getWidth()) * lengthOf()));
}

int WaveformView::markerNear (float x) const
{
    if (! zone.isValid() || lengthOf() == 0)
        return -1;
    const bool loop = (int) zone.getProperty ("loop", 0) != 0;
    int best = -1;
    float bestDist = 7.0f;
    for (int m = 0; m < 4; ++m)
    {
        if (m >= 2 && ! loop)
            continue;
        int v = (int) zone.getProperty (kMarkers[m].prop, m == 0 || m == 2 ? 0 : -1);
        if (v < 0) v = m == 3 ? ((int) zone.getProperty ("end", -1) < 0 ? lengthOf() : (int) zone.getProperty ("end")) : lengthOf();
        const float d = std::fabs (xOf (v) - x);
        if (d < bestDist) { bestDist = d; best = m; }
    }
    return best;
}

void WaveformView::mouseMove (const MouseEvent& e)
{
    setMouseCursor (markerNear ((float) e.x) >= 0 ? MouseCursor::LeftRightResizeCursor : MouseCursor::NormalCursor);
}

void WaveformView::mouseDown (const MouseEvent& e) { dragging = markerNear ((float) e.x); }
void WaveformView::mouseUp (const MouseEvent&)     { dragging = -1; }

void WaveformView::mouseDrag (const MouseEvent& e)
{
    if (dragging < 0 || ! zone.isValid())
        return;
    const int len = lengthOf();
    int v = sampleAt ((float) e.x);
    const int start = (int) zone.getProperty ("start", 0);
    const int end = (int) zone.getProperty ("end", -1) < 0 ? len : (int) zone.getProperty ("end");
    switch (dragging)
    {
        case 0: v = jlimit (0, end - 1, v); break;
        case 1: v = jlimit (start + 1, len, v); break;
        case 2: v = jlimit (start, end - 2, v); break;
        default: v = jlimit ((int) zone.getProperty ("loopStart", 0) + 2, end, v); break;
    }
    zone.setProperty (kMarkers[dragging].prop, (dragging == 1 && v >= len) ? -1 : v, nullptr);
    repaint();
    if (onEdited) onEdited();
}

void WaveformView::paint (Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    g.setColour (Colours::black.withAlpha (0.45f));
    g.fillRoundedRectangle (r, 4.0f);
    g.setColour (Palette::aluminium.withAlpha (0.3f));
    g.drawRoundedRectangle (r, 4.0f, 1.0f);

    const auto entry = zone.isValid() ? processor.sampleLibrary.entryForPath (zone.getProperty ("path").toString()) : nullptr;
    if (entry == nullptr)
    {
        if (status.isNotEmpty())
        {
            g.setColour (Palette::amber.withAlpha (0.9f));
            g.setFont (uiFont (11.0f));
            g.drawText (status, getLocalBounds().reduced (8, 4), Justification::topRight, true);
        }
        g.setColour (Palette::aluminium.withAlpha (0.7f));
        g.setFont (uiFont (13.0f));
        g.drawText (zone.isValid() ? String (CharPointer_UTF8 ("Loading\xe2\x80\xa6"))
                                   : String ("Drop audio files here, or LOAD one from the browser."),
                    getLocalBounds(), Justification::centred);
        return;
    }

    const int len = entry->data->length;
    const int start = (int) zone.getProperty ("start", 0);
    const int end = (int) zone.getProperty ("end", -1) < 0 ? len : (int) zone.getProperty ("end");
    const bool loop = (int) zone.getProperty ("loop", 0) != 0;
    const int ls = (int) zone.getProperty ("loopStart", 0);
    const int le = (int) zone.getProperty ("loopEnd", -1) < 0 ? end : (int) zone.getProperty ("loopEnd");

    // Outside start..end is dimmed; the loop region is tinted.
    const float cy = r.getCentreY(), h = r.getHeight() * 0.45f;
    if (loop)
    {
        g.setColour (Palette::petrolBlue.withAlpha (0.35f));
        g.fillRect (Rectangle<float>::leftTopRightBottom (xOf (ls), r.getY(), xOf (le), r.getBottom()));
    }
    const int buckets = SampleLibrary::kOverview;
    const float gain = monolith::dbToGain ((float) (double) zone.getProperty ("gain", 0.0));
    for (int px = 0; px < getWidth(); ++px)
    {
        const int b0 = px * buckets / std::max (1, getWidth()), b1 = std::max (b0 + 1, (px + 1) * buckets / std::max (1, getWidth()));
        float lo = 0.0f, hi = 0.0f;
        for (int b = b0; b < std::min (b1, buckets); ++b)
        {
            lo = std::min (lo, entry->peakMin[(size_t) b]);
            hi = std::max (hi, entry->peakMax[(size_t) b]);
        }
        const int sample = (int) ((int64) px * len / std::max (1, getWidth()));
        const bool inside = sample >= start && sample < end;
        g.setColour (inside ? Palette::amber.withAlpha (0.85f) : Palette::aluminium.withAlpha (0.25f));
        g.drawVerticalLine (px, cy - jlimit (0.0f, 1.0f, hi * gain) * h, cy - jlimit (-1.0f, 0.0f, lo * gain) * h + 1.0f);
    }

    // Markers
    g.setFont (uiFont (10.5f, true));
    for (int m = 0; m < 4; ++m)
    {
        if (m >= 2 && ! loop)
            continue;
        const int v = m == 0 ? start : m == 1 ? end : m == 2 ? ls : le;
        const float x = jlimit (1.0f, r.getRight() - 1.0f, xOf (v));
        g.setColour (m < 2 ? Palette::cashmere : Palette::terracotta);
        g.drawLine (x, r.getY(), x, r.getBottom(), 1.4f);
        g.drawText (kMarkers[m].label, Rectangle<float> (x + (m % 2 == 0 ? 2.0f : -14.0f), r.getY() + 2.0f, 12.0f, 12.0f),
                    Justification::centred);
    }
    if (grainPosition >= 0.0f)
    {
        // Granular: the cloud's centre and its spray (relative to start..end).
        const float x0 = xOf (start), x1 = xOf (end);
        const float cx = x0 + (x1 - x0) * grainPosition, w = (x1 - x0) * grainSpray;
        g.setColour (Palette::terracotta.withAlpha (0.22f));
        g.fillRect (Rectangle<float>::leftTopRightBottom (std::max (x0, cx - w), r.getY(), std::min (x1, cx + w), r.getBottom()));
        g.setColour (Palette::terracotta);
        g.drawLine (cx, r.getY(), cx, r.getBottom(), 1.6f);
    }
    if (status.isNotEmpty())
    {
        g.setColour (Palette::amber.withAlpha (0.9f));
        g.setFont (uiFont (11.0f));
        g.drawText (status, getLocalBounds().reduced (8, 4), Justification::topRight, true);
    }
    if (playhead >= 0.0f)
    {
        g.setColour (Colours::white.withAlpha (0.8f));
        const float x = playhead * r.getWidth();
        g.drawLine (x, r.getY(), x, r.getBottom(), 1.0f);
    }
}

// ============================================================================
// SampleBrowser
// ============================================================================

SampleBrowser::SampleBrowser (MonolithProcessor& p) : processor (p)
{
    search.setTextToShowWhenEmpty ("search name or tag", Palette::aluminium.withAlpha (0.6f));
    search.setColour (TextEditor::backgroundColourId, Colours::black.withAlpha (0.4f));
    search.setColour (TextEditor::outlineColourId, Palette::aluminium.withAlpha (0.3f));
    search.setColour (TextEditor::textColourId, Palette::cashmere);
    search.onTextChange = [this] { rescan(); };
    list.setColour (ListBox::backgroundColourId, Colours::black.withAlpha (0.35f));
    list.setRowHeight (20);
    for (auto* b : { &addFolder, &tagsButton, &auditionButton, &stopButton, &loadButton, &addButton })
    {
        b->getProperties().set ("noLamp", true);
        addAndMakeVisible (b);
    }
    addAndMakeVisible (search);
    addAndMakeVisible (list);

    addFolder.onClick = [this]
    {
        chooser = std::make_unique<FileChooser> ("Add a sample folder", SampleLibrary::defaultFolder());
        chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectDirectories,
                              [this] (const FileChooser& fc)
                              {
                                  const auto dir = fc.getResult();
                                  if (! dir.isDirectory()) return;
                                  auto folders = processor.sampleLibrary.getFolders();
                                  folders.addIfNotAlreadyThere (dir);
                                  processor.sampleLibrary.setFolders (folders);
                                  rescan();
                              });
    };
    tagsButton.onClick = [this] { editTags(); };
    auditionButton.onClick = [this] { if (selectedFile() != File()) processor.sampleLibrary.audition (selectedFile()); };
    stopButton.onClick = [this] { processor.sampleLibrary.stopAudition(); };
    loadButton.onClick = [this] { if (onLoad && selectedFile() != File()) onLoad (selectedFile(), true); };
    addButton.onClick = [this] { if (onLoad && selectedFile() != File()) onLoad (selectedFile(), false); };
    rescan();
}

void SampleBrowser::rescan()
{
    files = processor.sampleLibrary.scan (search.getText());
    list.updateContent();
    list.repaint();
}

File SampleBrowser::selectedFile() const
{
    const int row = list.getSelectedRow();
    return isPositiveAndBelow (row, files.size()) ? files[row] : File();
}

void SampleBrowser::paintListBoxItem (int row, Graphics& g, int w, int h, bool selectedRow)
{
    if (! isPositiveAndBelow (row, files.size()))
        return;
    if (selectedRow)
    {
        g.setColour (Palette::amber.withAlpha (0.25f));
        g.fillRect (0, 0, w, h);
    }
    const auto f = files[row];
    const auto tags = processor.sampleLibrary.getTags (f);
    g.setColour (Palette::cashmere);
    g.setFont (uiFont (12.0f));
    g.drawText (f.getFileName(), 6, 0, w - 8, h, Justification::centredLeft, true);
    if (! tags.isEmpty())
    {
        g.setColour (Palette::amber.withAlpha (0.8f));
        g.setFont (uiFont (10.5f));
        g.drawText (tags.joinIntoString (", "), 6, 0, w - 10, h, Justification::centredRight, true);
    }
}

void SampleBrowser::listBoxItemDoubleClicked (int row, const MouseEvent&)
{
    if (isPositiveAndBelow (row, files.size()))
        processor.sampleLibrary.audition (files[row]);
}

void SampleBrowser::editTags()
{
    const auto f = selectedFile();
    if (f == File())
        return;
    auto* w = new AlertWindow ("TAGS", f.getFileName() + "\nSeparate tags with commas.", MessageBoxIconType::NoIcon, this);
    w->addTextEditor ("tags", processor.sampleLibrary.getTags (f).joinIntoString (", "));
    w->addButton ("SAVE", 1, KeyPress (KeyPress::returnKey));
    w->addButton ("CANCEL", 0, KeyPress (KeyPress::escapeKey));
    w->enterModalState (true, ModalCallbackFunction::create ([safe = SafePointer<SampleBrowser> (this), w, f] (int result)
    {
        if (result != 1 || safe == nullptr)
            return;
        StringArray tags;
        tags.addTokens (w->getTextEditorContents ("tags"), ",", "");
        tags.trim();
        tags.removeEmptyStrings();
        safe->processor.sampleLibrary.setTags (f, tags);
        safe->list.repaint();
    }), true);
}

void SampleBrowser::resized()
{
    addFolder.setBounds (0, 20, 128, 24);
    tagsButton.setBounds (132, 20, 128, 24);
    search.setBounds (0, 48, 260, 24);
    list.setBounds (0, 76, 260, 196);
    auditionButton.setBounds (0, 278, 84, 26);
    stopButton.setBounds (88, 278, 60, 26);
    loadButton.setBounds (152, 278, 108, 26);
    addButton.setBounds (0, 308, 260, 26);
}

void SampleBrowser::paint (Graphics& g)
{
    g.setColour (Palette::cashmere);
    g.setFont (uiFont (12.5f, true));
    g.drawText ("BROWSER", Rectangle<float> (0, 0, 260, 16), Justification::centredLeft);
    g.setColour (Palette::aluminium.withAlpha (0.7f));
    g.setFont (uiFont (10.5f));
    g.drawText (String (files.size()) + " files", Rectangle<float> (0, 0, 260, 16), Justification::centredRight);
}

// ============================================================================
// ZoneField
// ============================================================================

ZoneField::ZoneField (const String& c, double lo, double hi, double step, const String& suffix) : caption (c)
{
    slider.setSliderStyle (Slider::LinearBar);
    slider.setRange (lo, hi, step);
    slider.setTextValueSuffix (suffix);
    slider.setColour (Slider::trackColourId, Palette::petrolBlue.withAlpha (0.6f));
    slider.setColour (Slider::backgroundColourId, Colours::black.withAlpha (0.45f));
    slider.setColour (Slider::textBoxTextColourId, Palette::cashmere);
    slider.setColour (Slider::textBoxOutlineColourId, Colours::transparentBlack);
    slider.setVelocityBasedMode (true);
    slider.onValueChange = [this] { if (onChange) onChange (slider.getValue()); };
    if (caption.startsWith ("KEY") || caption == "ROOT")
        slider.textFromValueFunction = [] (double v) { return noteName (v); };
    slider.updateText();
    addAndMakeVisible (slider);
}

void ZoneField::resized() { slider.setBounds (getLocalBounds().withTrimmedTop (16)); }

void ZoneField::paint (Graphics& g)
{
    g.setColour (Palette::cashmere.withAlpha (0.85f));
    g.setFont (uiFont (10.5f, true));
    g.drawText (caption, getLocalBounds().withHeight (14), Justification::centred);
}

// ============================================================================
// SampleSynthPage
// ============================================================================

SampleSynthPage::SampleSynthPage (MonolithProcessor& p, std::function<void()> onEdit)
    : processor (p), browser (p), waveform (p)
{
    auto& s = p.apvts;
    addAndMakeVisible (browser);
    addAndMakeVisible (waveform);
    browser.onLoad = [this] (const File& f, bool replace) { addFiles ({ f }, replace); };
    waveform.onEdited = [this] { zoneChanged(); };

    const char* names[] = { "PLAY", "GRANULAR", "TRANSFORM", "SPECTRAL", "FILTER / FX" };
    for (int i = 0; i < 5; ++i)
    {
        auto* b = subTabs.add (new TextButton (names[i]));
        b->setRadioGroupId (7301);
        b->setClickingTogglesState (true);
        b->onClick = [this, i] { showSubPage (i); };
        addAndMakeVisible (b);
    }
    editButton.setClickingTogglesState (false);
    editButton.onClick = std::move (onEdit);
    addAndMakeVisible (editButton);

    // ---- PLAY: zone bar ----
    zoneBox.onChange = [this] { selectZone (zoneBox.getSelectedItemIndex()); };
    for (int m = 0; m < (int) monolith::sample::LoopMode::Count; ++m)
        loopBox.addItem (String ("Loop: ") + monolith::sample::loopModeName ((monolith::sample::LoopMode) m), m + 1);
    loopBox.onChange = [this]
    {
        auto z = selectedZone();
        if (! z.isValid()) return;
        z.setProperty ("loop", loopBox.getSelectedItemIndex(), nullptr);
        if ((int) z.getProperty ("loopEnd", -1) < 0 && (int) z.getProperty ("loopStart", 0) == 0)
        {
            // A first loop: the second half of the sample, a reasonable start to edit from.
            const int len = (int) z.getProperty ("length", 0);
            z.setProperty ("loopStart", len / 2, nullptr);
        }
        waveform.repaint();
        zoneChanged();
    };
    normaliseButton.onClick = [this] { normalise(); };
    trimButton.onClick = [this] { trim(); };
    removeButton.onClick = [this]
    {
        auto zones = processor.sampleZones();
        if (isPositiveAndBelow (selected, zones.getNumChildren()))
            zones.removeChild (selected, nullptr);
        selected = std::max (0, selected - 1);
        refreshZones();
        zoneChanged();
    };
    for (auto* c : { (Component*) &zoneBox, (Component*) &loopBox, (Component*) &normaliseButton, (Component*) &trimButton, (Component*) &removeButton })
        addAndMakeVisible (c);
    for (auto* b : { &normaliseButton, &trimButton, &removeButton })
        b->getProperties().set ("noLamp", true);

    struct F { const char* prop; const char* caption; double lo, hi, step; const char* suffix; };
    const F defs[] = {
        { "keyLo", "KEY LO", 0, 127, 1, "" }, { "keyHi", "KEY HI", 0, 127, 1, "" }, { "root", "ROOT", 0, 127, 1, "" },
        { "velLo", "VEL LO", 1, 127, 1, "" }, { "velHi", "VEL HI", 1, 127, 1, "" }, { "rr", "ROUND R.", 0, 15, 1, "" },
        { "tune", "TUNE", -100, 100, 0.1, " ct" }, { "gain", "GAIN", -48, 24, 0.1, " dB" }, { "crossfade", "X-FADE", 0, 500, 1, " ms" },
    };
    for (const auto& d : defs)
    {
        auto* f = fields.add (new ZoneField (d.caption, d.lo, d.hi, d.step, d.suffix));
        const String prop (d.prop);
        f->onChange = [this, prop] (double v)
        {
            auto z = selectedZone();
            if (! z.isValid()) return;
            if (prop == "crossfade")
                z.setProperty (prop, roundToInt (v * 0.001 * 48000.0), nullptr);   // stored in samples (48 kHz reference)
            else if (prop == "tune" || prop == "gain")
                z.setProperty (prop, v, nullptr);
            else
                z.setProperty (prop, roundToInt (v), nullptr);
            waveform.repaint();
            zoneChanged();
        };
        addAndMakeVisible (f);
    }

    // ---- PLAY: playback controls ----
    playControls.push_back (std::make_unique<LabeledChoice> (s, MonolithProcessor::ssId ("interpolation"), "Interpolation"));
    for (const auto& [f, title] : std::initializer_list<std::pair<const char*, const char*>> {
             { "attack", "Attack" }, { "decay", "Decay" }, { "sustain", "Sustain" }, { "release", "Release" },
             { "transpose", "Transpose" }, { "start", "Start" } })
        playControls.push_back (std::make_unique<LabeledKnob> (s, MonolithProcessor::ssId (f), title));
    playControls.push_back (std::make_unique<LabeledKnob> (s, IDs::ssVolume, "Volume"));

    // ---- GRANULAR ----
    granularControls.push_back (std::make_unique<LabeledChoice> (s, MonolithProcessor::ssId ("mode"), "Mode"));
    granularControls.push_back (std::make_unique<LabeledChoice> (s, MonolithProcessor::ssId ("grain.shape"), "Grain Shape"));
    for (const auto& [f, title] : std::initializer_list<std::pair<const char*, const char*>> {
             { "grain.position", "Position" }, { "grain.scan", "Scan" }, { "grain.spray", "Spray" }, { "grain.size", "Size" },
             { "grain.density", "Density" }, { "grain.pitch", "Pitch Rnd" }, { "grain.pan", "Pan Spread" }, { "grain.reverse", "Reverse" } })
        granularControls.push_back (std::make_unique<LabeledKnob> (s, MonolithProcessor::ssId (f), title));

    // ---- TRANSFORM ----
    transformControls.push_back (std::make_unique<LabeledChoice> (s, MonolithProcessor::ssId ("mode"), "Mode"));
    transformControls.push_back (std::make_unique<ParamToggle> (s, MonolithProcessor::ssId ("transform.preserve"), "Formant Keep"));
    for (const auto& [f, title] : std::initializer_list<std::pair<const char*, const char*>> {
             { "transform.speed", "Speed" }, { "transform.formant", "Formant" }, { "transform.position", "Position" },
             { "transform.frame", "Scan Frame" }, { "transform.width", "Fold Width" }, { "transform.inertia", "Inertia" },
             { "transform.morph", "Morph" } })
        transformControls.push_back (std::make_unique<LabeledKnob> (s, MonolithProcessor::ssId (f), title));

    // ---- SPECTRAL ----
    spectralControls.push_back (std::make_unique<ParamToggle> (s, MonolithProcessor::specId (IDs::ssSpec, "on"), "Spectral"));
    spectralControls.push_back (std::make_unique<ParamToggle> (s, MonolithProcessor::specId (IDs::ssSpec, "freeze"), "Freeze"));
    for (const auto& [f, title] : std::initializer_list<std::pair<const char*, const char*>> {
             { "mix", "Mix" }, { "blur", "Blur" }, { "shift", "Shift" }, { "contrast", "Contrast" }, { "tilt", "Tilt" } })
        spectralControls.push_back (std::make_unique<LabeledKnob> (s, MonolithProcessor::specId (IDs::ssSpec, f), title));

    // ---- FILTER / FX ----
    fxControls.push_back (std::make_unique<LabeledChoice> (s, MonolithProcessor::ssId ("filter.type"), "Filter"));
    for (const auto& [f, title] : std::initializer_list<std::pair<const char*, const char*>> {
             { "filter.cutoff", "Cutoff" }, { "filter.resonance", "Resonance" }, { "filter.drive", "Drive" }, { "filter.keytrack", "Key Track" } })
        fxControls.push_back (std::make_unique<LabeledKnob> (s, MonolithProcessor::ssId (f), title));
    fxControls.push_back (std::make_unique<LabeledChoice> (s, MonolithProcessor::ssId ("fx.type"), "Distortion"));
    for (const auto& [f, title] : std::initializer_list<std::pair<const char*, const char*>> {
             { "fx.drive", "Drive" }, { "fx.mix", "Mix" }, { "fx.bits", "Bits" }, { "fx.rate", "Rate" } })
        fxControls.push_back (std::make_unique<LabeledKnob> (s, MonolithProcessor::ssId (f), title));

    for (auto* v : { &playControls, &granularControls, &transformControls, &spectralControls, &fxControls })
        for (auto& c : *v)
            addChildComponent (*c);

    refreshZones();
    showSubPage (0);
    startTimerHz (30);
}

SampleSynthPage::~SampleSynthPage() { stopTimer(); }

void SampleSynthPage::showSubPage (int index)
{
    subPage = index;
    subTabs[subPage]->setToggleState (true, dontSendNotification);
    const bool play = subPage == 0;
    waveform.setVisible (play || subPage == 1 || subPage == 2);
    for (auto* c : { (Component*) &zoneBox, (Component*) &loopBox, (Component*) &normaliseButton,
                     (Component*) &trimButton, (Component*) &removeButton })
        c->setVisible (play);
    for (auto& c : granularControls) c->setVisible (subPage == 1);
    for (auto& c : transformControls) c->setVisible (subPage == 2);
    for (auto* f : fields) f->setVisible (play);
    for (auto& c : playControls) c->setVisible (play);
    for (auto& c : spectralControls) c->setVisible (subPage == 3);
    for (auto& c : fxControls) c->setVisible (subPage == 4);
    repaint();
}

ValueTree SampleSynthPage::selectedZone()
{
    auto zones = processor.sampleZones();
    return isPositiveAndBelow (selected, zones.getNumChildren()) ? zones.getChild (selected) : ValueTree();
}

void SampleSynthPage::refreshZones()
{
    auto zones = processor.sampleZones();
    zoneBox.clear (dontSendNotification);
    for (int i = 0; i < zones.getNumChildren(); ++i)
    {
        const auto z = zones.getChild (i);
        zoneBox.addItem (String (i + 1) + ": " + z.getProperty ("name").toString() + "   ["
                         + noteName ((int) z.getProperty ("keyLo", 0)) + "-" + noteName ((int) z.getProperty ("keyHi", 127)) + "]", i + 1);
    }
    selectZone (jlimit (0, std::max (0, zones.getNumChildren() - 1), selected));
}

void SampleSynthPage::selectZone (int index)
{
    selected = std::max (0, index);
    const auto z = selectedZone();
    waveform.setZone (z);
    if (z.isValid())
        zoneBox.setSelectedItemIndex (selected, dontSendNotification);
    loopBox.setSelectedItemIndex (z.isValid() ? (int) z.getProperty ("loop", 0) : 0, dontSendNotification);
    const char* props[] = { "keyLo", "keyHi", "root", "velLo", "velHi", "rr", "tune", "gain", "crossfade" };
    const double defaults[] = { 0, 127, 60, 1, 127, 0, 0, 0, 0 };
    for (int i = 0; i < fields.size(); ++i)
    {
        double v = z.isValid() ? (double) z.getProperty (props[i], defaults[i]) : defaults[i];
        if (i == 8) v = v / 48.0;   // samples -> ms
        fields[i]->setValue (v);
        fields[i]->setEnabled (z.isValid());
    }
    for (auto* c : { (Component*) &loopBox, (Component*) &normaliseButton, (Component*) &trimButton, (Component*) &removeButton })
        c->setEnabled (z.isValid());
}

void SampleSynthPage::zoneChanged()
{
    rebuildPending = true;
    lastEdit = Time::getMillisecondCounterHiRes();
}

void SampleSynthPage::addFiles (const Array<File>& files, bool replace)
{
    auto zones = processor.sampleZones();
    if (replace)
        zones.removeAllChildren (nullptr);
    if (files.size() == 1)
        zones.appendChild (SampleLibrary::makeZone (files[0], 0, 127, 60), nullptr);
    else
        for (int i = 0; i < files.size(); ++i)
        {
            const int key = jlimit (0, 127, 36 + zones.getNumChildren());
            zones.appendChild (SampleLibrary::makeZone (files[i], key, key, key), nullptr);
        }
    selected = zones.getNumChildren() - 1;
    refreshZones();
    processor.rebuildSampleSynth();
}

bool SampleSynthPage::isInterestedInFileDrag (const StringArray& files)
{
    for (const auto& f : files)
        if (SampleLibrary::isAudioFile (File (f)))
            return true;
    return false;
}

void SampleSynthPage::filesDropped (const StringArray& names, int, int)
{
    Array<File> files;
    for (const auto& f : names)
        if (SampleLibrary::isAudioFile (File (f)))
            files.add (File (f));
    addFiles (files, false);
}

void SampleSynthPage::normalise()
{
    auto z = selectedZone();
    if (auto e = processor.sampleLibrary.entryForPath (z.getProperty ("path").toString()))
    {
        const float peak = e->data->peak();
        if (peak > 1.0e-6f)
        {
            z.setProperty ("gain", -20.0 * std::log10 ((double) peak) - 0.3, nullptr);   // peak at -0.3 dBFS
            selectZone (selected);
            zoneChanged();
        }
    }
}

void SampleSynthPage::trim()
{
    // Start and end markers to where the sound rises above / falls below -60 dBFS.
    auto z = selectedZone();
    auto e = processor.sampleLibrary.entryForPath (z.getProperty ("path").toString());
    if (e == nullptr)
        return;
    const auto& d = *e->data;
    auto loud = [&d] (int i)
    {
        for (int c = 0; c < d.numChannels; ++c)
            if (std::fabs (d.channel (c)[i]) > 0.001f) return true;
        return false;
    };
    int first = 0, last = d.length - 1;
    while (first < d.length && ! loud (first)) ++first;
    while (last > first && ! loud (last)) --last;
    if (first >= d.length)
        return;
    z.setProperty ("start", first, nullptr);
    z.setProperty ("end", last + 1 >= d.length ? -1 : last + 1, nullptr);
    waveform.repaint();
    zoneChanged();
}

void SampleSynthPage::timerCallback()
{
    // Paths / hashes found by the loader, and the waveform once a file is in.
    processor.applySampleFixes();
    if (rebuildPending && Time::getMillisecondCounterHiRes() - lastEdit > 60.0)
    {
        rebuildPending = false;
        processor.rebuildSampleSynth();
        refreshZones();
    }

    const String now = processor.sampleLibrary.pendingJobs.load() > 0 ? String (CharPointer_UTF8 ("loading\xe2\x80\xa6"))
                                                                       : processor.sampleLibrary.lastError();
    if (now != status)
    {
        status = now;
        waveform.status = now;
        waveform.repaint();
    }

    // Position overlay on the waveform: grain position and spray, or the transform position.
    const bool granular = subPage == 1, transform = subPage == 2;
    auto raw = [this] (const char* f) { return processor.apvts.getRawParameterValue (MonolithProcessor::ssId (f))->load(); };
    const float gp = granular ? raw ("grain.position") : transform ? raw ("transform.position") : -1.0f;
    const float gs = granular ? raw ("grain.spray") : 0.0f;
    const int modeNow = (int) raw ("mode");
    if (transform && modeNow != shownMode)
    {
        shownMode = modeNow;
        repaint();   // the explanation follows the mode
    }
    if (std::fabs (gp - waveform.grainPosition) > 1.0e-4f || std::fabs (gs - waveform.grainSpray) > 1.0e-4f)
    {
        waveform.grainPosition = gp;
        waveform.grainSpray = gs;
        waveform.repaint();
    }

    const int zone = processor.sampler.uiZoneIndex.load();
    const float pos = zone == selected ? processor.sampler.uiPlayPosition.load() : -1.0f;
    if (std::fabs (pos - waveform.playhead) > 0.001f)
    {
        waveform.playhead = pos;
        waveform.repaint();
    }
}

void SampleSynthPage::resized()
{
    browser.setBounds (40, 0, 260, 336);
    const int tabX[] = { 316, 392, 520, 662, 766 }, tabW[] = { 72, 124, 138, 100, 104 };
    for (int i = 0; i < subTabs.size(); ++i)
        subTabs[i]->setBounds (tabX[i], 0, tabW[i], 26);
    editButton.setBounds (874, 0, 86, 26);

    waveform.setBounds (kWave);
    zoneBox.setBounds (316, 146, 236, 24);
    loopBox.setBounds (558, 146, 150, 24);
    normaliseButton.setBounds (714, 146, 92, 24);
    trimButton.setBounds (810, 146, 64, 24);
    removeButton.setBounds (878, 146, 82, 24);
    for (int i = 0; i < fields.size(); ++i)
        fields[i]->setBounds (316 + i * 72, 176, 68, 40);

    playControls[0]->setBounds (316, 240, 122, 48);
    for (size_t i = 1; i < playControls.size(); ++i)
        playControls[i]->setBounds (446 + (int) (i - 1) * 74, 222, 72, 112);

    granularControls[0]->setBounds (316, 148, 150, 48);
    granularControls[1]->setBounds (476, 148, 150, 48);
    for (size_t i = 2; i < granularControls.size(); ++i)
        granularControls[i]->setBounds (316 + (int) (i - 2) * 81, 210, 78, 124);

    transformControls[0]->setBounds (316, 148, 150, 48);
    transformControls[1]->setBounds (476, 166, 130, 28);
    for (size_t i = 2; i < transformControls.size(); ++i)
        transformControls[i]->setBounds (316 + (int) (i - 2) * 92, 210, 88, 124);

    spectralControls[0]->setBounds (316, 60, 120, 28);
    spectralControls[1]->setBounds (316, 100, 120, 28);
    for (size_t i = 2; i < spectralControls.size(); ++i)
        spectralControls[i]->setBounds (460 + (int) (i - 2) * 100, 40, 96, 130);

    fxControls[0]->setBounds (316, 64, 150, 48);
    for (int i = 1; i <= 4; ++i)
        fxControls[(size_t) i]->setBounds (480 + (i - 1) * 100, 36, 96, 124);
    fxControls[5]->setBounds (316, 220, 150, 48);
    for (int i = 6; i <= 9; ++i)
        fxControls[(size_t) i]->setBounds (480 + (i - 6) * 100, 196, 96, 124);
}

void SampleSynthPage::paint (Graphics& g)
{
    g.setColour (Palette::aluminium.withAlpha (0.25f));
    g.drawLine (306.0f, 4.0f, 306.0f, 330.0f, 1.0f);
    if (subPage == 0)
        rule (g, 316.0f, 960.0f, 222.0f);
    else if (subPage == 1)
    {
        g.setColour (Palette::aluminium.withAlpha (0.8f));
        g.setFont (uiFont (11.5f));
        g.drawFittedText (CharPointer_UTF8 ("Mode Granular: notes play a cloud of grains from the selected zones. "
                                            "The red line is the position, the shaded band the spray."),
                          Rectangle<int> (640, 146, 320, 52), Justification::centredLeft, 3);
        rule (g, 316.0f, 960.0f, 204.0f);
    }
    else if (subPage == 2)
    {
        const char* help[] = {
            "Mode Classic plays the zones as recorded. Choose a transform mode here.",
            "Mode Granular: use the GRANULAR page.",
            "Stretch: Speed changes the length, not the pitch. Formant moves the vocal colour; Formant Keep holds it when the pitch moves.",
            "Scan: one frame at Position becomes a wavetable at the key's pitch. Scan Frame sets its length; move Position to sweep.",
            "Scrub: the playhead follows Position with Inertia, like tape under a finger. Silent when it rests.",
            "Fold: plays at the key's pitch and turns back at Position +- Fold Width.",
            "Morph: blends the spectrum of this zone with the next zone. Morph 0 = this one, 1 = the next.",
        };
        const int m = jlimit (0, 6, shownMode);
        g.setColour (Palette::aluminium.withAlpha (0.8f));
        g.setFont (uiFont (11.5f));
        g.drawFittedText (CharPointer_UTF8 (help[m]), Rectangle<int> (616, 146, 344, 56), Justification::centredLeft, 4);
        rule (g, 316.0f, 960.0f, 204.0f);
    }
    else if (subPage == 4)
    {
        g.setColour (Palette::cashmere);
        g.setFont (uiFont (12.5f, true));
        g.drawText ("FILTER", Rectangle<float> (316, 38, 200, 16), Justification::centredLeft);
        g.drawText (CharPointer_UTF8 ("CHARACTER  \xc2\xb7  DISTORTION  \xc2\xb7  BITS  \xc2\xb7  RATE"), Rectangle<float> (316, 176, 420, 16), Justification::centredLeft);
        rule (g, 316.0f, 960.0f, 170.0f);
    }
    else if (subPage == 3)
    {
        g.setColour (Palette::aluminium.withAlpha (0.8f));
        g.setFont (uiFont (12.0f));
        g.drawFittedText (CharPointer_UTF8 ("The Sample Synth's own spectral module: freeze, blur, shift, contrast and tilt, "
                                            "with its own ON switch (as on every engine)."),
                          Rectangle<int> (316, 200, 640, 60), Justification::topLeft, 3);
    }
}
