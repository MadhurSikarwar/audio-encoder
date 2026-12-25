#include "Dialogs.h"

namespace yosegi
{
using namespace ui; using juce::Graphics; using juce::File; using Just = juce::Justification;

/* ---------- frame ---------- */
ui::Button* DialogBody::button (const String& label, std::function<void()> run, ui::Button::Style st) { auto* b = footer.add (new ui::Button (label, st)); b->onClick = std::move (run); return b; }
DialogFrame::DialogFrame (std::unique_ptr<DialogBody> b) : body (std::move (b)) { addAndMakeVisible (*body); addAndMakeVisible (x); for (auto* f : body->footer) addAndMakeVisible (f); x.onClick = [this] { ask(); }; body->close = [this] { onClose(); }; setWantsKeyboardFocus (true); setFocusContainerType (FocusContainerType::keyboardFocusContainer); setTitle (body->title); }
void DialogFrame::resized()
{
    int foot = body->footer.isEmpty() ? 0 : 50; box = getLocalBounds().withSizeKeepingCentre (std::min (getWidth() - 40, body->wantWidth), std::min (getHeight() - 40, body->wantHeight + 46 + foot)); auto r = box; auto h = r.removeFromTop (46); x.setBounds (h.removeFromRight (40).withSizeKeepingCentre (26, 26)); if (foot) { auto f = r.removeFromBottom (foot).reduced (16, 11); for (auto* b : body->footer) { b->setBounds (f.removeFromRight (std::max (72, b->idealWidth() + 8))); f.removeFromRight (8); } } body->setBounds (r.reduced (16, 0));
}
void DialogFrame::paint (Graphics& g)
{
    g.fillAll (col::edge.withAlpha (0.72f)); const auto b = box.toFloat(); const auto shape = mitre (b, 22); g.setColour (juce::Colours::black.withAlpha (0.45f)); g.fillPath (mitre (b.expanded (8), 26)); g.setColour (col::base); g.fillPath (shape);
    { juce::Graphics::ScopedSaveState st (g); g.reduceClipRegion (shape); const auto head = b.withHeight (46); g.setColour (col::raised); g.fillRect (head); const float from = b.getX() + b.getWidth() * 0.62f; fillInlay (g, slant (head.withLeft (from).withTrimmedRight (46), 26, true, true), col::red, 30, head.getTopLeft(), 0.12f); }
    g.setColour (col::frame); g.strokePath (shape, juce::PathStrokeType (1.2f)); g.setColour (col::skin); g.setFont (type (17, semibold)); g.drawText (body->title, box.withHeight (46).withTrimmedLeft (22).withWidth ((int) (box.getWidth() * 0.6f)), Just::centredLeft, true); if (! body->footer.isEmpty()) { g.setColour (col::line); g.fillRect (box.getX() + 16, box.getBottom() - 50, box.getWidth() - 32, 1); }
}
bool DialogFrame::keyPressed (const juce::KeyPress& k) { if (k == juce::KeyPress::escapeKey) ask(); return true; }
void DialogFrame::mouseDown (const juce::MouseEvent& e) { if (! box.contains (e.getPosition())) ask(); }

/* ---------- small shared pieces ---------- */
struct Text : juce::Component { Text (String t, juce::Colour c = col::dim) : text (std::move (t)), colour (c) { setInterceptsMouseClicks (false, false); } String text; juce::Colour colour; void set (const String& t) { if (t != text) { text = t; repaint(); } } void paint (Graphics& g) override { g.setColour (colour); g.setFont (type()); g.drawFittedText (text, getLocalBounds(), Just::topLeft, 8, 1.f); } };
struct Heading : juce::Component { explicit Heading (String t) : text (std::move (t)) { setInterceptsMouseClicks (false, false); } String text; void paint (Graphics& g) override { g.setColour (col::skin); g.setFont (type (13, semibold)); g.drawText (text, getLocalBounds(), Just::bottomLeft); } };
struct Field : juce::TextEditor { explicit Field (const String& name) { setTitle (name); setFont (type()); setIndents (6, 4); } };

/** Stacks labelled rows into a column. */
struct Column
{
    juce::Rectangle<int> r; int label = 92; void row (juce::Component& c, int h = 28) { c.setBounds (r.removeFromTop (h).reduced (0, 2)); } void field (juce::Component& c, int h = 28) { c.setBounds (r.removeFromTop (h).withTrimmedLeft (label).reduced (0, 2)); }
};

/* ---------- export ---------- */
class ExportDialog : public DialogBody, private juce::Timer
{
public:
    ExportDialog (Session& x, const String& arg) : s (x), set (x.project().exporting)
    {
        title = "Export"; wantWidth = 800; wantHeight = 520; const auto& p = s.project(); if (arg.startsWith ("track:")) { scope = { ExportScope::tracks, { arg.substring (6) } }; } else if (arg == "range") scope = { ExportScope::range, {} }; else if (arg.isNotEmpty()) scope = { ExportScope::media, { arg } }; set = fitted (set, p.sampleRate);
        for (auto* c : std::initializer_list<juce::Component*> { &presetLabel, &preset, &keep, &drop, &whatHead, &formatHead, &loudHead, &tagHead, &fileType, &rate, &channels, &depth, &control, &bitrate, &quality, &video, &dither, &normalise, &tail, &lufs, &ceiling, &chooseCover, &clearCover, &note, &result, &show, &replaceOld, &keepBoth, &skipOld, &items }) addChildComponent (c); for (auto* c : std::initializer_list<juce::Component*> { &presetLabel, &preset, &keep, &whatHead, &formatHead, &loudHead, &tagHead, &fileType, &rate, &channels, &normalise, &chooseCover, &note, &result, &items }) c->setVisible (true);
        if (scope.kind != ExportScope::media) { what = std::make_unique<Segments> (juce::StringArray { "Full mix", "Time selection", "Separate tracks" }, "What to export"); addAndMakeVisible (*what); what->buttons[1]->setEnabled (s.range.has_value()); what->buttons[1]->setTooltip (s.range ? String() : String ("Drag across the ruler to select a time range first")); what->onPick = [this] (int i) { scope.kind = (ExportScope::Kind) i; if (i == 2 && scope.ids.empty()) for (auto& t : s.project().tracks) scope.ids.push_back (t->id); fill(); refresh(); }; } fill();
        juce::StringArray n; for (auto& f : formats()) n.add (f.label); fileType.setItems (n); fileType.onChange = [this] { change ([this] { set.format = formats()[(size_t) fileType.index()].key; }); }; rate.onChange = [this] { change ([this] { set.sampleRate = format (set.format).rates[(size_t) rate.index()]; }); }; channels.setItems ({ "Stereo", "Mono" }); channels.onChange = [this] { change ([this] { set.channels = 2 - channels.index(); }); }; depth.onChange = [this] { change ([this] { set.bitDepth = format (set.format).depths[(size_t) depth.index()]; }); }; control.setItems ({ "Constant bitrate", "Variable bitrate" }); control.onChange = [this] { change ([this] { set.vbr = control.index() == 1; }); }; bitrate.onChange = [this] { change ([this] { set.bitrate = rates[(size_t) bitrate.index()]; }); }; juce::StringArray q; for (int i = 0; i < 10; ++i) q.add (String (i) + (i == 0 ? " (best)" : i == 9 ? " (smallest)" : "")); quality.setItems (q); quality.onChange = [this] { change ([this] { set.quality = quality.index(); }); }; video.setItems ({ "1920 x 1080", "3840 x 2160", "1080 x 1080, square", "1080 x 1920, vertical" }); video.onChange = [this] { change ([this] { set.videoSize = sizes[video.index()]; }); };
        dither.onClick = [this] { change ([this] { set.dither = dither.getToggleState(); }); }; normalise.onClick = [this] { change ([this] { set.normalise = normalise.getToggleState(); }); }; tail.setRange (0, 30, 1, "s"); tail.setTitle ("Extra time for reverb"); tail.onValue = [this] (double v) { change ([&] { set.tail = v; }); }; lufs.setRange (-40, -6, 1, "LUFS"); lufs.setTitle ("Loudness target"); lufs.onValue = [this] (double v) { change ([&] { set.lufs = v; }); }; ceiling.setRange (-9, 0, 1, "dBTP"); ceiling.setTitle ("Peak ceiling"); ceiling.onValue = [this] (double v) { change ([&] { set.ceiling = v; }); };
        for (auto [k, l] : { std::pair { "title", "Title" }, { "artist", "Artist" }, { "album", "Album" }, { "composer", "Composer" }, { "genre", "Genre" }, { "date", "Year" }, { "comment", "Comment" } }) { auto* f = tags.add (new Field (l)); keys.add (k); f->setText (set.tags[k], false); if (String (k) == "title") f->setTextToShowWhenEmpty (p.name, col::faint); f->onTextChange = [this, f, k = String (k)] { set.tags[k] = f->getText(); }; addAndMakeVisible (f); }
        chooseCover.onClick = [this] { chooser = std::make_unique<juce::FileChooser> ("Choose a cover image", File::getSpecialLocation (File::userPicturesDirectory), "*.jpg;*.jpeg;*.png"); chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [w = SafePointer<ExportDialog> (this)] (const juce::FileChooser& c) { if (w && c.getResult() != File()) w->change ([&] { w->set.cover = c.getResult().getFullPathName(); }); }); }; clearCover.onClick = [this] { change ([this] { set.cover.clear(); }); }; preset.onChange = [this] { usePreset(); }; keep.onClick = [this] { auto n2 = s.exportPresets().size(); s.saveExportPreset ("My export " + String ((int) n2 + 1), set); loadPresets(); s.say ("Saved as My export " + String ((int) n2 + 1)); }; drop.onClick = [this] { const int i = preset.index() - 1 - (int) builtin().size(); const auto mine = s.exportPresets(); if (i >= 0 && i < (int) mine.size()) { s.deletePreset ("export", mine[(size_t) i].first); loadPresets(); refresh(); } }; show.onClick = [this] { if (! done.empty()) done[0].file.revealToUser(); }; replaceOld.onClick = [this] { answer (0); }; keepBoth.onClick = [this] { answer (1); }; skipOld.onClick = [this] { answer (2); }; replaceOld.setTooltip ("Write over the files that are there"); keepBoth.setTooltip ("Keep the files that are there, and give the new ones a number"); skipOld.setTooltip ("Export only what is not there yet");
        go = button ("Export...", [this] { start(); }, ui::Button::Style::primary); stopButton = button ("Close", [this] { if (job) s.jobs.cancel (job->id); else if (! waiting.empty()) { waiting.clear(); result.set ({}); refresh(); } else close(); }); loadPresets(); refresh(); startTimerHz (12);
    }
    ~ExportDialog() override { if (job) s.jobs.cancel (job->id); }
    bool canClose() const override { return job == nullptr; }
    void runTo (const File& f) override { run ({ f }, scope); }
    void runInto (const File& d) override
    {
        const String ext = format (set.format).ext; std::vector<File> out; for (auto& id : scope.ids) { auto f = d.getChildFile (legal (s.project().name + " - " + nameOf (id)) + "." + ext); while (std::find (out.begin(), out.end(), f) != out.end()) f = f.getSiblingFile (f.getFileNameWithoutExtension() + " 2." + ext); out.push_back (f); } offer (out);
    }
    /** Starts at once when no file is in the way, and asks otherwise. */
    void offer (const std::vector<File>& targets)
    {
        juce::StringArray there; for (auto& f : targets) if (f.existsAsFile()) there.add (f.getFileName()); if (there.isEmpty()) { run (targets, scope); return; } const int n = there.size(), all = (int) targets.size(); if (n > 3) { there.removeRange (3, n); there.add ("..."); }
        waiting = targets; done.clear(); show.setVisible (false); result.colour = col::brass; result.set ((all == 1 ? String ("This file is") : String (n) + " of " + String (all) + (n == 1 ? " files is" : " files are")) + " already in the folder: " + there.joinIntoString (", ")); refresh();
    }
    /** 0 replaces what is there, 1 gives the new files other names, 2 leaves them out. */
    void answer (int how)
    {
        auto files = std::exchange (waiting, {}); auto what_ = scope; result.set ({});
        if (how == 1) for (size_t i = 0; i < files.size(); ++i) { const auto f = files[i]; auto taken = [&] (const File& x) { return x.exists() || std::find (files.begin(), files.begin() + (std::ptrdiff_t) i, x) != files.begin() + (std::ptrdiff_t) i; }; for (int k = 2; taken (files[i]); ++k) files[i] = f.getSiblingFile (f.getFileNameWithoutExtension() + " (" + String (k) + ")" + f.getFileExtension()); }
        if (how == 2) { std::vector<File> left; std::vector<String> ids; for (size_t i = 0; i < files.size(); ++i) if (! files[i].existsAsFile()) { left.push_back (files[i]); if (i < scope.ids.size()) ids.push_back (scope.ids[i]); } files = left; what_.ids = ids; }
        if (files.empty()) { result.colour = col::text; result.set ("Nothing was exported, because every file is already there."); refresh(); return; } run (files, what_);
    }
    void run (const std::vector<File>& targets, const ExportScope& what_)
    {
        s.edit ([this] (Project& p) { p.exporting = set; }, "export"); done.clear(); show.setVisible (false); result.set ({}); auto w = SafePointer<ExportDialog> (this);
        job = s.runExport (what_, set, targets, [w] (std::vector<Exported> r) { if (! w) return; w->job = nullptr; w->done = std::move (r); w->report(); w->refresh(); }, [w] (const String& e) { if (! w) return; w->job = nullptr; w->result.colour = col::red; w->result.set (e.isEmpty() ? "Export stopped" : e); w->refresh(); }); refresh();
    }
    ExportSettings set; ExportScope scope;

    void refresh()
    {
        const auto& f = format (set.format); const bool lossy = f.lossy, mp4 = set.format == "mp4", tracks = scope.kind == ExportScope::tracks, files = scope.kind == ExportScope::media; if (what) what->show (scope.kind); fileType.show ((int) (&f - formats().data())); juce::StringArray r; int at = 0; for (size_t i = 0; i < f.rates.size(); ++i) { r.add (num (f.rates[i] / 1000.0, f.rates[i] % 1000 ? 1 : 0) + " kHz" + (f.rates[i] == s.project().sampleRate ? " (project)" : "")); if (f.rates[i] == set.sampleRate) at = (int) i; } rate.setItems (r); rate.show (at); channels.show (2 - set.channels);
        juce::StringArray d; for (size_t i = 0; i < f.depths.size(); ++i) { d.add (f.depths[i] == 32 ? "32-bit float" : String (f.depths[i]) + "-bit"); if (f.depths[i] == set.bitDepth) at = (int) i; } depth.setItems (d); if (! lossy) depth.show (at); control.show (set.vbr ? 1 : 0); rates.clear(); for (int b : { 64, 96, 128, 160, 192, 224, 256, 320, 384, 512 }) if (b <= maxBitrate (set)) rates.push_back (b); if (std::find (rates.begin(), rates.end(), set.bitrate) == rates.end()) rates.push_back (set.bitrate); std::sort (rates.begin(), rates.end()); juce::StringArray b; for (int v : rates) b.add (String (v) + " kbps"); bitrate.setItems (b); bitrate.show ((int) (std::find (rates.begin(), rates.end(), set.bitrate) - rates.begin())); quality.show (set.quality); for (int i = 0; i < 4; ++i) if (set.videoSize == sizes[i]) video.show (i);
        const bool byQuality = lossy && set.vbr && set.format != "opus"; depth.setVisible (! lossy); dither.setVisible (! lossy && set.bitDepth != 32); dither.setButtonText ("Dither to " + String (set.bitDepth) + "-bit"); control.setVisible (lossy); bitrate.setVisible (lossy && ! byQuality); quality.setVisible (byQuality); video.setVisible (mp4); dither.setToggleState (set.dither, juce::dontSendNotification); normalise.setToggleState (set.normalise, juce::dontSendNotification); tail.setValue (set.tail); tail.setVisible (scope.kind == ExportScope::mix || tracks); lufs.setValue (set.lufs); ceiling.setValue (set.ceiling); lufs.setVisible (set.normalise); ceiling.setVisible (set.normalise); clearCover.setVisible (set.cover.isNotEmpty()); items.setVisible (tracks || files); drop.setVisible (preset.index() > (int) builtin().size());
        const File c (set.cover); cover = c.existsAsFile() ? juce::ImageFileFormat::loadFrom (c) : juce::Image(); bool compressed = false; for (auto& [k, m] : s.project().media) compressed |= m.info.bitDepth == 0 && m.kind != Media::Kind::stem; String t; if (tracks) t = "Each file has the track's own effects, volume and pan, but not its buses or the master."; else if (files) t = "Files are exported on their own, without track effects."; if (mp4 && set.cover.isEmpty()) t = "A video needs a cover image."; else if (set.format == "wav" && set.cover.isNotEmpty()) t = "WAV files cannot hold artwork, so it is left out."; else if (lossy && compressed && t.isEmpty()) t = "Some recordings are already compressed. They are decoded once and encoded once here. WAV or FLAC avoids another loss."; note.set (t);
        const double secs = s.exportSeconds (scope, set.tail); const bool asking = ! waiting.empty(); for (auto* k : { &replaceOld, &keepBoth, &skipOld }) k->setVisible (asking); go->setEnabled (! job && ! asking && secs > 0 && ! (mp4 && set.cover.isEmpty())); go->setButtonText (job ? "Exporting..." : "Export..."); stopButton->setButtonText (job ? "Stop" : asking ? "Cancel" : "Close"); for (auto* k : getChildren()) if (k != &result && k != &show) k->setEnabled (! job && (! asking || k == &replaceOld || k == &keepBoth || k == &skipOld)); resized(); repaint();
    }

private:
    struct Items : juce::Component { juce::OwnedArray<juce::ToggleButton> b; void resized() override { auto r = getLocalBounds(); for (auto* x : b) x->setBounds (r.removeFromTop (24)); } }; static constexpr const char* sizes[] { "1920x1080", "3840x2160", "1080x1080", "1080x1920" };
    Session& s; Text presetLabel { "Preset" }; Choice preset { "Export preset" }; ui::Button keep { "Save as preset" }, drop { "Delete" }; Heading whatHead { "What to export" }, formatHead { "Format" }, loudHead { "Loudness" }, tagHead { "Tags and artwork" }; std::unique_ptr<Segments> what; juce::Viewport list; Items items; Choice fileType { "File type" }, rate { "Sample rate" }, channels { "Channels" }, depth { "Bit depth" }, control { "Rate control" }, bitrate { "Bitrate" }, quality { "Quality" }, video { "Video size" }; juce::ToggleButton dither, normalise { "Set integrated loudness" }; NumberBox tail, lufs, ceiling; juce::OwnedArray<Field> tags; juce::StringArray keys; ui::Button chooseCover { "Choose cover..." }, clearCover { "Remove", ui::Button::Style::quiet }, show { "Show in folder" }, replaceOld { "Replace" }, keepBoth { "Rename new" }, skipOld { "Skip" }; std::vector<File> waiting; /* files to write once it is clear what happens to those that are already there */ Text note { {} }, result { {} }; ui::Button *go = nullptr, *stopButton = nullptr; std::vector<int> rates; juce::Image cover; Jobs::Ptr job; std::vector<Exported> done; std::unique_ptr<juce::FileChooser> chooser; juce::Rectangle<int> coverBox, status; std::vector<std::pair<String, juce::Rectangle<int>>> labels;

    static const std::vector<std::pair<String, std::function<void (ExportSettings&)>>>& builtin()
    {
        static const std::vector<std::pair<String, std::function<void (ExportSettings&)>>> v { { "Master file, WAV 24-bit", [] (auto& e) { e.format = "wav"; e.bitDepth = 24; e.dither = true; e.normalise = false; } }, { "Streaming upload, FLAC at -14 LUFS", [] (auto& e) { e.format = "flac"; e.bitDepth = 24; e.normalise = true; e.lufs = -14; e.ceiling = -1; } }, { "YouTube video at -14 LUFS", [] (auto& e) { e.format = "mp4"; e.sampleRate = 48000; e.vbr = false; e.bitrate = 320; e.normalise = true; e.lufs = -14; e.ceiling = -1; } },
            { "Podcast, MP3 192 at -16 LUFS", [] (auto& e) { e.format = "mp3"; e.sampleRate = 44100; e.vbr = false; e.bitrate = 192; e.normalise = true; e.lufs = -16; e.ceiling = -1; } }, { "Share as MP3 320", [] (auto& e) { e.format = "mp3"; e.sampleRate = 44100; e.vbr = false; e.bitrate = 320; e.normalise = false; } }, { "Broadcast, WAV at -23 LUFS", [] (auto& e) { e.format = "wav"; e.sampleRate = 48000; e.bitDepth = 24; e.normalise = true; e.lufs = -23; e.ceiling = -1; } }, { "Small file, Opus 128", [] (auto& e) { e.format = "opus"; e.sampleRate = 48000; e.vbr = true; e.bitrate = 128; e.normalise = false; } } }; return v;
    }
    void loadPresets() { juce::StringArray n { "Custom settings" }; for (auto& b : builtin()) n.add (b.first); for (auto& [k, v] : s.exportPresets()) n.add (k); preset.setItems (n); preset.show (0); }
    void usePreset() { const int i = preset.index() - 1; if (i >= 0) { const auto old = set; if (i < (int) builtin().size()) builtin()[(size_t) i].second (set); else { const auto mine = s.exportPresets(); set = mine[(size_t) i - builtin().size()].second; set.tags = old.tags; set.cover = old.cover; } set = fitted (set, s.project().sampleRate); } refresh(); }
    void change (const std::function<void()>& f) { f(); set = fitted (set, s.project().sampleRate); preset.show (0); refresh(); }
    void fill()
    {
        items.b.clear(); auto add = [this] (const String& id, const String& name) { auto* b = items.b.add (new juce::ToggleButton (name)); b->setToggleState (std::find (scope.ids.begin(), scope.ids.end(), id) != scope.ids.end(), juce::dontSendNotification); b->onClick = [this, b, id] { std::erase (scope.ids, id); if (b->getToggleState()) scope.ids.push_back (id); refresh(); }; items.addAndMakeVisible (b); };
        if (scope.kind == ExportScope::tracks) for (auto& t : s.project().tracks) add (t->id, t->name); if (scope.kind == ExportScope::media && ! scope.ids.empty()) { const auto& all = s.project().media; const auto it = all.find (scope.ids[0]); if (it != all.end()) { const auto root = it->second.parentId.isEmpty() ? it->first : it->second.parentId; for (auto& [k, m] : all) if (k == root || m.parentId == root) add (k, m.name); } }
    }
    void timerCallback() override { if (job) repaint (status); }
    void report()
    {
        String t; for (auto& d : done) { t << d.file.getFileName() << ": " << File::descriptionOfSizeInBytes (d.bytes) << ", " << d.info.codec.toUpperCase() << ", " << num (d.info.sampleRate / 1000.0, d.info.sampleRate % 1000 ? 1 : 0) << " kHz"; if (d.loudness && std::isfinite (d.loudness->integrated)) t << ", " << String (d.loudness->integrated, 1) << " LUFS, peak " << String (d.loudness->truePeakDb, 1) << " dBTP"; if (d.clipped > 0) t << ". " << d.clipped << " samples clipped, so lower the master or set a loudness target"; t << "\n"; } result.colour = col::text; result.set (t.trimEnd()); show.setVisible (! done.empty());
    }
    static String legal (const String& n) { const auto l = File::createLegalFileName (n).trim(); return l.isEmpty() ? String ("Untitled") : l; }
    String nameOf (const String& id) const { const auto& p = s.project(); if (scope.kind == ExportScope::media) return p.media.at (id).name; const auto* t = p.track (id); return t ? t->name : String ("Track"); }
    void start()
    {
        const auto& p = s.project(); const String ext = format (set.format).ext; const bool many = (scope.kind == ExportScope::tracks || scope.kind == ExportScope::media) && scope.ids.size() > 1;
        const auto folder = s.file == File() ? File::getSpecialLocation (File::userMusicDirectory) : s.file.getParentDirectory(); if (many)
        {
            chooser = std::make_unique<juce::FileChooser> ("Choose a folder for the files", folder); chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [w = SafePointer<ExportDialog> (this)] (const juce::FileChooser& c) { if (w && c.getResult() != File()) w->runInto (c.getResult()); }); return;
        }
        const auto name = legal (scope.ids.empty() || scope.kind == ExportScope::mix || scope.kind == ExportScope::range ? p.name : nameOf (scope.ids[0])); chooser = std::make_unique<juce::FileChooser> ("Export to", folder.getChildFile (name + "." + ext), "*." + ext); chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting, [w = SafePointer<ExportDialog> (this), ext] (const juce::FileChooser& c) { if (! w || c.getResult() == File()) return; const auto chosen = c.getResult(), f = chosen.withFileExtension (ext); if (f == chosen) w->run ({ f }, w->scope); else w->offer ({ f }); }); // Windows has asked about the name as it was typed
    }
    void resized() override
    {
        labels.clear(); auto r = getLocalBounds().withTrimmedTop (10); auto top = r.removeFromTop (28); presetLabel.setBounds (top.removeFromLeft (52).withTrimmedTop (5)); keep.setBounds (top.removeFromRight (keep.idealWidth() + 4)); top.removeFromRight (6); if (drop.isVisible()) { drop.setBounds (top.removeFromRight (58)); top.removeFromRight (6); } preset.setBounds (top.reduced (0, 2)); status = r.removeFromBottom (24); auto out = r.removeFromBottom (done.empty() && result.text.isEmpty() ? 0 : 44); if (show.isVisible()) show.setBounds (out.removeFromRight (112).withSizeKeepingCentre (106, 26)); if (! waiting.empty()) for (auto* k : { &skipOld, &keepBoth, &replaceOld }) { k->setBounds (out.removeFromRight (k->idealWidth() + 8).withSizeKeepingCentre (k->idealWidth() + 4, 26)); } result.setBounds (out.withTrimmedTop (4));
        auto left = r.removeFromLeft (r.getWidth() / 2 - 14); r.removeFromLeft (28); Column a { left }, b { r }; auto put = [this] (Column& c, const char* n, juce::Component& k) { if (! k.isVisible()) return; labels.emplace_back (n, c.r.withHeight (28).withWidth (c.label)); c.field (k); }; a.row (whatHead, 28); if (what) a.row (*what, 30); if (items.isVisible()) a.row (items, std::min (150, items.b.size() * 24 + 4)); put (a, "Extra time", tail); a.row (formatHead, 30); put (a, "File type", fileType); put (a, "Sample rate", rate); put (a, "Channels", channels); put (a, "Bit depth", depth); put (a, "Rate control", control); put (a, "Bitrate", bitrate); put (a, "Quality", quality); put (a, "Video size", video); if (dither.isVisible()) a.field (dither); a.r.removeFromTop (4); note.setBounds (a.r.removeFromTop (54));
        b.row (loudHead, 28); b.row (normalise); put (b, "Target", lufs); put (b, "Peak ceiling", ceiling); b.row (tagHead, 30); for (int i = 0; i < tags.size(); ++i) put (b, tags[i]->getTitle().toRawUTF8(), *tags[i]); b.r.removeFromTop (6); auto c = b.r.removeFromTop (76); coverBox = c.removeFromLeft (76); c.removeFromLeft (16); chooseCover.setBounds (c.removeFromTop (28).removeFromLeft (chooseCover.idealWidth() + 6)); c.removeFromTop (6); clearCover.setBounds (c.removeFromTop (26).removeFromLeft (70));
    }
    void paint (Graphics& g) override
    {
        g.setFont (type()); g.setColour (col::dim); for (auto& [n, r] : labels) g.drawText (n, r, Just::centredLeft); g.setColour (col::well); g.fillRect (coverBox); if (cover.isValid()) g.drawImage (cover, coverBox.toFloat(), juce::RectanglePlacement::fillDestination); else { g.setColour (col::faint); g.drawText ("No cover", coverBox, Just::centred); }
        if (job) { auto r = status.withTrimmedTop (4); g.setColour (col::text); const auto m = job->message(); g.drawText (m.isEmpty() ? "Starting" : m, r.removeFromLeft (r.getWidth() / 2), Just::centredLeft, true); g.drawText (String (juce::roundToInt (job->progress * 100)) + " %", r.removeFromRight (44), Just::centredRight); const auto b = r.toFloat().withSizeKeepingCentre ((float) r.getWidth() - 8, 10); g.setColour (col::raised); g.fillPath (slant (b, 5)); fillInlay (g, slant (b.withWidth (10 + (b.getWidth() - 10) * (float) job->progress.load()), 5), col::brass, 14, b.getTopLeft(), 0, 1, true); }
        else { const double secs = s.exportSeconds (scope, set.tail); const auto e = estimateSize (set, secs); g.setColour (col::dim); g.drawText (timeText ((int64) (secs * 1000), 1000, 0) + " of audio, " + (e ? (set.format == "wav" ? "" : "about ") + File::descriptionOfSizeInBytes ((int64) *e) : String ("size depends on the music")) + (set.format == "mp4" ? " plus the picture" : ""), status, Just::bottomLeft); }
    }
};

/* ---------- separation ---------- */
/* ---------- extras ---------- */
/** FFmpeg and Demucs are programs of their own. This installs them on request and says how they are. */
class ExtrasDialog : public DialogBody
{
public:
    explicit ExtrasDialog (Session& x) : s (x)
    {
        title = "Set up extras"; wantWidth = 560; wantHeight = 250; for (size_t i = 0; i < 2; ++i) { auto& q = part[i]; addAndMakeVisible (q.go); q.go.setEnabled (false); q.go.onClick = [this, i] { run (i); }; } button ("Close", [this] { close(); }); look();
    }
    void paint (Graphics& g) override
    {
        const char* names[] { "FFmpeg", "Vocal and instrument separation" }; const char* what[] { "Opens and saves audio files. Yosegi cannot import or export without it.", "Demucs with PyTorch and Python. Needs up to 6 GB of space and a good connection." };
        for (size_t i = 0; i < 2; ++i) { auto r = row (i); const auto& q = part[i]; g.setColour (q.ready ? col::green : q.busy ? col::brass : col::faint); const juce::Point<float> c ((float) r.getX() + 9, (float) r.getY() + 13); if (q.ready || q.busy) g.fillPath (hexagon (c, 8)); else g.strokePath (hexagon (c, 7), juce::PathStrokeType (1.8f)); r.removeFromLeft (28); g.setColour (col::skin); g.setFont (type (14.5f, semibold)); g.drawText (names[i], r.removeFromTop (24).withTrimmedRight (120), Just::centredLeft); g.setColour (q.failed ? col::red.brighter (0.35f) : col::dim); g.setFont (type()); g.drawFittedText (q.note.isNotEmpty() ? q.note : String (what[i]), r.removeFromTop (38).withTrimmedRight (120), Just::topLeft, 2, 1.f); }
    }
    void resized() override { for (size_t i = 0; i < 2; ++i) part[i].go.setBounds (row (i).removeFromRight (104).withHeight (28).translated (0, 6)); }

private:
    struct Part { ui::Button go { "Install" }; bool ready = false, busy = false, failed = false; String note; }; std::array<Part, 2> part; Session& s; juce::Rectangle<int> row (size_t i) const { return getLocalBounds().withTrimmedTop (16 + (int) i * 84).withHeight (70); }
    void look()
    {
        s.jobs.start ("Check extras", [] (const Job&) { bool f = true; try { toolPath ("ffmpeg"); toolPath ("ffprobe"); } catch (const std::exception&) { f = false; } return std::pair (f, separationSupport()); }, [w = SafePointer<ExtrasDialog> (this)] (const std::pair<bool, SeparationSupport>& r)
        { if (! w) return; const bool ok[] { r.first, r.second.ready }; for (size_t i = 0; i < 2; ++i) { auto& q = w->part[i]; q.ready = ok[i]; if (ok[i]) { q.failed = false; q.note = i ? (r.second.gpu.isNotEmpty() ? "Ready, on " + r.second.gpu : String ("Ready, on the processor. A recent NVIDIA card would be many times faster.")) : String ("Ready"); } q.go.setButtonText (ok[i] ? "Installed" : "Install"); q.go.setEnabled (! ok[i] && ! q.busy); } w->repaint(); });
    }
    void run (size_t i)
    {
        auto& q = part[i]; q.busy = true; q.failed = false; q.note = "Starting..."; q.go.setEnabled (false); repaint(); juce::StringArray cmd { "powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", helperFile ("setup.ps1").getFullPathName(), "-Part", i ? "separation" : "ffmpeg" }; auto say_ = [w = SafePointer<ExtrasDialog> (this), i] (const String& l) { juce::MessageManager::callAsync ([w, i, l] { if (w && w->part[i].busy) { w->part[i].note = l; w->repaint(); } }); };
        s.jobs.start (i ? "Set up separation" : "Install FFmpeg", [cmd, say_] (const Job& j) { String last; runTool (cmd, j, [&] (const String& l) { if (l.trim().isEmpty()) return; last = l.trim(); j.update (0.5, last); say_ (last); }); return last; }, [w = SafePointer<ExtrasDialog> (this), i, &x = s] (const String& last) { x.say (last); if (w) { w->part[i].busy = false; w->look(); } }, Jobs::heavy, [w = SafePointer<ExtrasDialog> (this), i] (const String& e) { if (! w) return; auto& p = w->part[i]; p.busy = false; p.failed = e.isNotEmpty(); p.note = e.isEmpty() ? String ("Stopped") : e; p.go.setEnabled (true); w->repaint(); });
    }
};

class SeparateDialog : public DialogBody
{
public:
    SeparateDialog (Session& x, const String& id) : s (x)
    {
        opt.mediaId = id; title = "Separate " + s.project().media.at (id).name; wantWidth = 560; wantHeight = 372; for (auto& m : separationModels()) { auto* b = models.add (new juce::ToggleButton (m.label)); b->setRadioGroupId (7); b->onClick = [this, k = String (m.key)] { opt.model = k; repaint(); }; b->setToggleState (opt.model == m.key, juce::dontSendNotification); addAndMakeVisible (b); }
        for (auto* c : std::initializer_list<juce::Component*> { &device, &passes, &place, &drums, &note, &problem }) addAndMakeVisible (c); passes.setItems ({ "1, fastest", "2 averaged, twice as long", "4 averaged, four times as long" }); passes.show (0); passes.onChange = [this] { opt.passes = 1 << passes.index(); }; bool used = false; for (auto& t : s.project().tracks) for (auto& c : t->clips) used |= c.mediaId == id; place.setButtonText (used ? "Put stems on new tracks and mute the original" : "Put stems on new tracks"); place.setToggleState (true, juce::dontSendNotification); place.onClick = [this] { opt.place = place.getToggleState(); drums.setVisible (opt.place); }; drums.labelWidth = 100; drums.show (0); drums.onEdit = [this] (double v, const String&) { opt.drumsDb = v; };
        go = button ("Separate", [this] { s.separate (opt); close(); }, ui::Button::Style::primary); button ("Cancel", [this] { close(); }); fix = button ("Set it up", [&q = s] { juce::MessageManager::callAsync ([&q] { q.openDialog ("extras", {}); }); }); fix->setVisible (false); go->setEnabled (false); problem.set ("Checking the graphics card and models..."); device.setItems ({ "Checking..." }); device.show (0);
        s.jobs.start ("Check separation", [] (const Job&) { return separationSupport(); }, [w = SafePointer<SeparateDialog> (this)] (const SeparationSupport& r) { if (! w) return; w->gpu = r.gpu.isNotEmpty(); w->problem.colour = col::red; w->problem.set (r.problem); w->go->setEnabled (r.ready); w->fix->setVisible (! r.ready); w->device.setItems (w->gpu ? juce::StringArray { "Graphics card, " + r.gpu, "Processor" } : juce::StringArray { "Processor (no CUDA graphics card found)" }); w->device.show (0); w->device.onChange = [w] { w->opt.device = ! w->gpu ? Device::cpu : w->device.index() ? Device::cpu : Device::gpu; }; });
    }
    SeparateOptions opt; bool ready() const { return go->isEnabled(); }
    void resized() override { auto r = getLocalBounds().withTrimmedTop (10); rows.clear(); for (auto* b : models) { auto q = r.removeFromTop (44); rows.push_back (q); b->setBounds (q.withHeight (24)); } r.removeFromTop (6); Column c { r, 100 }; c.field (device); c.field (passes); c.field (place); c.row (drums); r = c.r; r.removeFromTop (4); problem.setBounds (r.removeFromTop (problem.text.isEmpty() ? 0 : 38)); note.setBounds (r); }
    void paint (Graphics& g) override { g.setFont (type (12.5f)); g.setColour (col::dim); for (size_t i = 0; i < rows.size(); ++i) { const auto& m = separationModels()[i]; juce::StringArray n; for (auto* q : m.stems) n.add (q); const auto last = n[n.size() - 1]; n.remove (n.size() - 1); auto text = n.joinIntoString (", ") + " and " + last; text = text.substring (0, 1).toUpperCase() + text.substring (1); g.drawText (text + ". " + m.note, rows[i].withTrimmedTop (22).withTrimmedLeft (22), Just::topLeft, true); } g.setFont (type()); g.drawText ("Run on", 0, device.getY(), 96, device.getHeight(), Just::centredLeft); g.drawText ("Passes", 0, passes.getY(), 96, passes.getHeight(), Just::centredLeft); }

private:
    Session& s; juce::OwnedArray<juce::ToggleButton> models; std::vector<juce::Rectangle<int>> rows; Choice device { "Run on" }, passes { "Passes" }; juce::ToggleButton place; ParamRow drums { "Drums level", -60, 6, 0, 0.5, "dB" }; Text note { "Stems come from a neural network, not from filters. The drums stem holds the percussion it recognises, so a little may stay in Other. Lower it to leave room for your own playing." }, problem { {} }; ui::Button *go, *fix; bool gpu = false;
};

/* ---------- smaller dialogs ---------- */
class AlignDialog : public DialogBody
{
public:
    AlignDialog (Session& x, const String& c) : s (x), id (c)
    {
        const auto* me = s.project().clip (id).second; title = "Align " + (me ? me->name : String ("clip")); wantHeight = 118; juce::StringArray n; for (auto& t : s.project().tracks) for (auto& k : t->clips) if (k.id != id) { others.push_back (k.id); n.add (t->name == k.name ? k.name : k.name + " (" + t->name + ")"); } addAndMakeVisible (pick); addAndMakeVisible (note); pick.setItems (n); pick.show (0); auto* go = button ("Align", [this] { s.align (id, others[(size_t) std::max (0, pick.index())]); close(); }, ui::Button::Style::primary); go->setEnabled (! others.empty()); button ("Cancel", [this] { close(); }); if (others.empty()) note.set ("Put another recording on the timeline first, then align this one to it.");
    }
    void resized() override { auto r = getLocalBounds().withTrimmedTop (12); Column c { r }; c.field (pick); c.r.removeFromTop (8); note.setBounds (c.r); } void paint (Graphics& g) override { g.setColour (col::dim); g.setFont (type()); g.drawText ("Match to", 0, pick.getY(), 90, pick.getHeight(), Just::centredLeft); }

private:
    Session& s; const String id; std::vector<String> others; Choice pick { "Match to" }; Text note { "Works best when both recordings share some sound, such as two microphones or a camera that heard the song. Otherwise they are matched by rhythm, which can land a beat early or late." };
};

class NameDialog : public DialogBody
{
public:
    NameDialog (const String& t, const String& initial, const String& verb, std::function<void (String)> done) { title = t; wantWidth = 400; wantHeight = 58; addAndMakeVisible (name); name.setText (initial, false); auto ok = [this, done] { const auto n = name.getText().trim(); if (n.isEmpty()) return; done (n); close(); }; button (verb, ok, ui::Button::Style::primary); button ("Cancel", [this] { close(); }); name.onReturnKey = ok; name.onEscapeKey = [this] { close(); }; }
    void resized() override { name.setBounds (getLocalBounds().withTrimmedTop (16).removeFromTop (28)); } void parentHierarchyChanged() override { if (isShowing()) { name.grabKeyboardFocus(); name.selectAll(); } }

private:
    Field name { "Name" };
};

class RecoverDialog : public DialogBody
{
public:
    explicit RecoverDialog (Session& x) : s (x) { title = "Recover unsaved work"; build(); button ("Decide later", [this] { close(); }); }
    void build() { rows.clear(); list = s.autosaves(); for (size_t i = 0; i < list.size() && i < 8; ++i) { auto* a = rows.add (new ui::Button ("Recover", ui::Button::Style::primary)); a->onClick = [this, i] { auto& q = s; const auto what = list[i]; close(); q.safely ([&q, what] { q.recover (what); }); }; auto* b = rows.add (new ui::Button ("Discard")); b->onClick = [this, i] { s.discard (list[i]); juce::MessageManager::callAsync ([w = SafePointer<RecoverDialog> (this)] { if (! w) return; w->build(); if (w->list.empty()) w->close(); }); }; addAndMakeVisible (a); addAndMakeVisible (b); } wantHeight = 48 + rows.size() / 2 * 44; if (auto* f = dynamic_cast<DialogFrame*> (getParentComponent())) f->refit(); }
    void resized() override { auto r = getLocalBounds().withTrimmedTop (38); for (int i = 0; i + 1 < rows.size(); i += 2) { auto q = r.removeFromTop (44).reduced (0, 8); rows[i]->setBounds (q.removeFromRight (78)); q.removeFromRight (6); rows[i + 1]->setBounds (q.removeFromRight (70)); } }
    void paint (Graphics& g) override { g.setFont (type()); g.setColour (col::text); g.drawText ("Yosegi closed before these projects were saved.", 0, 8, getWidth(), 24, Just::centredLeft); int y = 40; for (size_t i = 0; i < list.size() && i < 8; ++i, y += 44) { g.setColour (col::skin); g.drawText (list[i].name, 0, y, getWidth() - 160, 18, Just::centredLeft, true); g.setColour (col::dim); g.drawText (list[i].saved.toString (true, true, false), 0, y + 17, getWidth() - 160, 18, Just::centredLeft); } }

private:
    Session& s; std::vector<Autosaved> list; juce::OwnedArray<ui::Button> rows;
};

class QuestionDialog : public DialogBody
{
public:
    QuestionDialog (const String& t, const String& m, std::function<void()> save, std::function<void()> discard) : note (m, col::text) { title = t; wantWidth = 440; wantHeight = 56; addAndMakeVisible (note); auto then = [this] (std::function<void()> f) { return [this, f] { auto run = f; close(); run(); }; }; button ("Save", then (save), ui::Button::Style::primary); button ("Cancel", [this] { close(); }); button ("Don't save", then (discard)); }
    void resized() override { note.setBounds (getLocalBounds().withTrimmedTop (18)); }

private:
    Text note;
};
std::unique_ptr<DialogBody> saveQuestion (const String& p, std::function<void()> a, std::function<void()> b) { return std::make_unique<QuestionDialog> ("Save changes to " + p + "?", "Your changes will be lost if you don't save them.", std::move (a), std::move (b)); }

class AudioDialog : public DialogBody
{
public:
    explicit AudioDialog (Session& x) : s (x), select (x.audio.devices, 0, 32, 1, 8, false, false, true, false) { title = "Audio settings"; wantWidth = 560; wantHeight = 400; addAndMakeVisible (view); view.setViewedComponent (&select, false); view.setScrollBarsShown (true, false); addAndMakeVisible (note); button ("Done", [this] { close(); }, ui::Button::Style::primary); }
    ~AudioDialog() override { s.audio.saveSetup(); s.notify (projectChange); }
    void resized() override { auto r = getLocalBounds().withTrimmedTop (10); note.setBounds (r.removeFromBottom (40)); view.setBounds (r); select.setSize (view.getWidth() - 12, std::max (view.getHeight(), select.getHeight())); }

private:
    Session& s; juce::Viewport view; juce::AudioDeviceSelectorComponent select; Text note { "ASIO, or Windows Audio in exclusive or low-latency mode, gives the shortest delay for recording. Turn on inputs here to record." };
};

const std::vector<Shortcut>& shortcuts()
{
    static const std::vector<Shortcut> v { { "Space", "Play or pause, or play the selection" }, { "Shift+Space", "Play on past the selection" }, { "Home", "Go to start" }, { "R", "Record on armed tracks" }, { "[ and ]", "Previous and next take" }, { "L", "Loop the time selection" }, { "K", "Metronome" }, { "T", "Tap tempo" }, { "A", "Compare with the original" }, { "Shift+A", "Compare with the reference song" }, { "S", "Split at the playhead" }, { "Del", "Delete clips, or audio in the selection" }, { "Shift+Del", "Delete and close the gap" }, { "Left, Right", "Nudge clips 10 ms, or move the playhead" }, { "Shift or Ctrl+Left", "Nudge by a beat, or by 1 ms" }, { "Alt+Left, Alt+Right", "Jump to the previous or next stroke or edge" }, { "Shift+Alt+Left, Right", "Select up to there" }, { "Ctrl+L", "Lock or unlock clips" }, { "Ctrl+G, Ctrl+Shift+G", "Group and ungroup clips" }, { "Ctrl+D", "Duplicate clips" }, { "Ctrl+X, Ctrl+C", "Cut and copy sound or clips" }, { "Ctrl+V", "Paste, replacing what is there" }, { "Ctrl+Shift+V", "Paste and make room" }, { "Ctrl+A", "Select all clips" }, { "M", "Add section marker" }, { "B", "Add beat marker" }, { "V, C", "Select tool, split tool" }, { "N", "Snapping on or off" }, { "+ and -", "Zoom in and out" }, { "Ctrl+Up, Ctrl+Down", "Taller or shorter waveforms" }, { "Z", "Zoom to selection" }, { "Shift+Z", "Show everything" }, { "Ctrl+Z, Ctrl+Y", "Undo and redo" }, { "Ctrl+T, Ctrl+B", "Add track, add bus" }, { "Ctrl+Shift+T", "Add instrument" }, { "Q", "Quantise notes" }, { "Ctrl+I", "Import" }, { "Ctrl+N, Ctrl+O", "New project, open project" }, { "Ctrl+S, Ctrl+Shift+S", "Save, save as" }, { "Ctrl+E", "Export" }, { "Esc", "Clear selection" }, { "?", "This list" } }; return v;
}
class ShortcutsDialog : public DialogBody
{
public:
    ShortcutsDialog() { title = "Keyboard and mouse"; wantWidth = 780; wantHeight = 34 + 17 * (int) ((shortcuts().size() + 20) / 2); }
    void paint (Graphics& g) override
    {
        static const std::vector<Shortcut> mouse { { "Scroll", "Move through tracks" }, { "Shift+scroll", "Move in time" }, { "Ctrl+scroll", "Zoom at the pointer" }, { "Alt+scroll", "Track height" }, { "Drag on a waveform", "Select sound" }, { "Drag a clip's name bar", "Move the clip" }, { "Shift+click", "Stretch the selection" }, { "Double-click volume line", "Add or remove a point" }, { "Drag on the ruler", "Select time" }, { "Alt+drag a clip", "Copy it" }, { "Alt+drag a clip's edge", "Stretch it" }, { "Ctrl+Alt+drag a clip", "Slide the sound inside it" }, { "Shift+drag a control", "Fine adjustment" }, { "Double-click a control", "Reset it" }, { "Middle drag", "Move the view" }, { "Drag on the spectrogram", "Select a region" }, { "Scroll on the spectrogram", "Zoom frequency" }, { "Alt+scroll on it", "Size of the brush" }, { "Scroll on an EQ point", "Change its Q" } };
        // Keys fill the first column and run on into the second, above the mouse actions.
        auto r = getLocalBounds().withTrimmedTop (12); const auto& keys = shortcuts(); const size_t half = (keys.size() + mouse.size() + 2) / 2; auto left = r.removeFromLeft (r.getWidth() / 2 - 8); r.removeFromLeft (16);
        auto list = [&g] (juce::Rectangle<int>& a, const std::vector<Shortcut>& v, size_t from, size_t to) { for (size_t i = from; i < std::min (to, v.size()); ++i) { auto q = a.removeFromTop (17); g.setFont (type (13, medium)); g.setColour (col::brass); g.drawText (v[i].keys, q.removeFromLeft (150), Just::centredLeft); g.setFont (type()); g.setColour (col::text); g.drawText (v[i].what, q, Just::centredLeft, true); } };
        list (left, keys, 0, half); list (r, keys, half, keys.size()); r.removeFromTop (10); list (r, mouse, 0, mouse.size());
    }
};

std::unique_ptr<DialogBody> makeDialog (Session& s, const String& n, const String& arg)
{
    if (n == "export") return std::make_unique<ExportDialog> (s, arg); if (n == "separate" && s.project().media.contains (arg)) return std::make_unique<SeparateDialog> (s, arg); if (n == "align") return std::make_unique<AlignDialog> (s, arg); if (n == "shortcuts") return std::make_unique<ShortcutsDialog>(); if (n == "recover") return std::make_unique<RecoverDialog> (s); if (n == "audio") return std::make_unique<AudioDialog> (s); if (n == "extras") return std::make_unique<ExtrasDialog> (s);
    if (n == "savechain") if (s.project().effectsOf (arg)) return std::make_unique<NameDialog> ("Save effect chain", (s.project().track (arg) ? s.project().track (arg)->name : s.project().clip (arg).second->name) + " chain", "Save", [&s, arg] (const String& name) { if (const auto* q = s.project().effectsOf (arg)) { s.saveChainPreset (name, *q); s.say ("Saved " + name); } }); return nullptr;
}
} // namespace yosegi
