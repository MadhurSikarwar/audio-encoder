#include "DialogParts.h"
#include "Dialogs.h"

namespace yosegi
{
using namespace ui; using juce::Graphics; using juce::File; using Just = juce::Justification; using State = Batch::State;

/** Converts files and folders without a project. The dialog only shows the queue, which is the session's own. */
class ConvertDialog : public DialogBody, public juce::FileDragAndDropTarget, private juce::ListBoxModel, private juce::Timer
{
public:
    explicit ConvertDialog (Session& x) : s (x), q (x.batch)
    {
        title = "Convert files"; wantWidth = 1120; wantHeight = 700; q.watched = true; list.setModel (this); list.setRowHeight (50); list.setTitle ("Files to convert"); list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
        for (auto* c : std::initializer_list<juce::Component*> { &list, &addFiles, &addFolder, &clear, &formatHead, &loudHead, &tagHead, &coverHead, &limit, &copy, &tagMode, &coverMode, &note, &question, &choose }) addAndMakeVisible (c); for (auto* c : std::initializer_list<juce::Component*> { &largest, &cover, &existing }) addChildComponent (c); sound.addTo (*this); tags.addTo (*this);
        auto& c = q.settings; sound.onChange = cover.onChange = [this] { refresh(); }; tagMode.onPick = [this, &c] (int i) { c.tags = (ConvertSettings::Keep) i; refresh(); }; coverMode.onPick = [this, &c] (int i) { c.cover = (ConvertSettings::Keep) i; refresh(); }; copy.onClick = [this, &c] { c.copy = copy.getToggleState(); refresh(); }; copy.setTooltip ("Files that already are what you ask for are not compressed a second time. Their tags and artwork still follow your choice.");
        limit.onClick = [this, &c] { c.megabytes = limit.getToggleState() ? size : 0; refresh(); }; largest.setRange (0.1, 4000, 1, "MB"); largest.setTitle ("Largest size"); largest.onValue = [this, &c] (double v) { c.megabytes = size = v; refresh(); }; if (c.megabytes > 0) size = c.megabytes;
        addFiles.onClick = [this] { chooser = std::make_unique<juce::FileChooser> ("Choose files to convert", File::getSpecialLocation (File::userMusicDirectory), "*.mp3;*.wav;*.flac;*.aac;*.m4a;*.ogg;*.opus;*.aif;*.aiff;*.wma;*.mp4;*.mov;*.mkv;*.avi;*.webm"); chooser->launchAsync (Chooser::openMode | Chooser::canSelectFiles | Chooser::canSelectMultipleItems, [w = SafePointer<ConvertDialog> (this)] (const juce::FileChooser& f) { juce::StringArray a; for (auto& p : f.getResults()) a.add (p.getFullPathName()); if (w && ! a.isEmpty()) w->take (a); }); };
        addFolder.onClick = [this] { pickFolder ("Choose a folder to convert", [this] (const File& f) { take ({ f.getFullPathName() }); }); }; choose.onClick = [this] { pickFolder ("Choose a folder for the new files", [this] (const File& f) { saveIn (f); }); }; clear.onClick = [this] { q.removeFinished(); refresh(); }; clear.setTooltip ("Takes finished files off the list. The files themselves stay."); existing.onAnswer = [this] (Existing::Answer a) { answer (a); };
        go = button ("Convert", [this] { start(); }, ui::Button::Style::primary); shut = button ("Close", [this] { if (asking.empty()) { close(); return; } asking.clear(); refresh(); }); hold = button ("Pause all", [this] { const bool on = ! allPaused(); for (auto& i : std::vector<Batch::Ptr> (q.items)) q.pause (*i, on); refresh(); }); stop = button ("Cancel all", [this] { for (auto st : { State::waiting, State::running }) for (auto& i : q.all (st)) q.cancel (*i); refresh(); }); refresh(); startTimerHz (12);
    }
    ~ConvertDialog() override { q.watched = false; list.setModel (nullptr); }
    void runInto (const File& d) override { saveIn (d); start(); }

    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; } void fileDragEnter (const juce::StringArray&, int, int) override { over = true; repaint(); } void fileDragExit (const juce::StringArray&) override { over = false; repaint(); } void filesDropped (const juce::StringArray& f, int, int) override { over = false; take (f); repaint(); }

    void resized() override
    {
        labels.clear(); auto r = getLocalBounds().withTrimmedTop (10); auto top = r.removeFromTop (28); for (auto* b : { &addFiles, &addFolder }) { b->setBounds (top.removeFromLeft (b->idealWidth() + 8).reduced (0, 1)); top.removeFromLeft (6); } clear.setBounds (top.removeFromRight (clear.idealWidth() + 8).reduced (0, 1)); summary = top.reduced (10, 0);
        auto save = r.removeFromBottom (38).withTrimmedTop (4).withTrimmedBottom (5); if (existing.isVisible()) { existing.setBounds (save.removeFromRight (existing.idealWidth())); question.setBounds (save.withTrimmedTop (6)); where = {}; } else { choose.setBounds (save.removeFromRight (choose.idealWidth() + 8).reduced (0, 1)); where = save; }
        const bool fields = q.settings.tags == ConvertSettings::change; auto set = r.removeFromBottom (fields ? 28 + 30 + 7 * 26 + 2 : 28 + 6 * 28); auto pre = r.removeFromBottom (34); sound.placePreset (pre.withTrimmedTop (4).withHeight (28)); r.removeFromBottom (8); const int gap = 26, w = (set.getWidth() - 3 * gap) / 4; auto next = [&] { Column c { set.removeFromLeft (w), 88, &labels }; set.removeFromLeft (gap); return c; };
        auto a = next(); a.row (formatHead); sound.placeFormat (a); auto b = next(); b.row (loudHead); sound.placeLoudness (b); if (limit.isVisible()) b.row (limit); b.put ("Largest size", largest); if (copy.isVisible()) b.row (copy); auto t = next(); t.row (tagHead); t.row (tagMode, 30); tags.place (t, 26); auto c = next(); c.row (coverHead); c.row (coverMode, 30); if (cover.isVisible()) { c.r.removeFromTop (6); cover.setBounds (c.r.removeFromTop (76)); } c.r.removeFromTop (8); note.setBounds (c.r);
        r.removeFromTop (8); box = r; list.setBounds (r.reduced (1));
    }
    void paint (Graphics& g) override
    {
        g.setFont (type()); g.setColour (col::dim); for (auto& [n, r] : labels) g.drawText (n, r, Just::centredLeft); g.drawText (told, summary, Just::centredLeft, true); if (! where.isEmpty()) { auto r = where; g.drawText ("Save in", r.removeFromLeft (60), Just::centredLeft); g.setColour (q.folder == File() ? col::faint : col::skin); g.drawText (q.folder == File() ? String ("You choose a folder when you start") : q.folder.getFullPathName(), r.withTrimmedRight (10), Just::centredLeft, true); }
        g.setColour (col::well); g.fillRect (box); if (! q.items.empty()) { if (over) { g.setColour (col::brass); g.drawRect (box, 2); } return; } const auto shape = mitre (box.toFloat().reduced (14), 26); g.setColour (over ? col::raised : col::base); g.fillPath (shape); { juce::Path dashes; const float gaps[] { 9, 7 }; juce::PathStrokeType (1.6f).createDashedStroke (dashes, shape, gaps, 2); g.setColour (over ? col::brass : col::frame); g.fillPath (dashes); }
        const auto mid = box.toFloat().getCentre(); const bool roomy = box.getHeight() > 170; if (roomy) drawMark (g, { mid.x, mid.y - 34 }, 28); const int y = (int) mid.y + (roomy ? 10 : -22); g.setColour (col::skin); g.setFont (type (17, semibold)); g.drawText ("Drop audio files or folders here", box.withY (y).withHeight (24), Just::centred); g.setColour (col::dim); g.setFont (type()); g.drawText ("Your files are never changed. The new ones go to a folder you choose.", box.withY (y + 24).withHeight (20), Just::centred);
    }

private:
    using Chooser = juce::FileBrowserComponent;
    /** One file: what it is, how far it is, and what can be done with it. */
    struct Row : juce::Component, juce::SettableTooltipClient
    {
        explicit Row (ConvertDialog& x) : d (x) { for (auto* b : { &hold, &stop, &again, &show }) addChildComponent (b); hold.onClick = [this] { d.q.pause (*item, ! item->paused); d.refresh(); }; stop.onClick = [this] { later ([] (ConvertDialog& w, const Batch::Ptr& i) { if (i->state == State::waiting || i->state == State::running) w.q.cancel (*i); else w.q.remove (i); }); }; again.onClick = [this] { later ([] (ConvertDialog& w, const Batch::Ptr& i) { w.begin ({ i }); }); }; show.onClick = [this] { item->to.revealToUser(); }; }
        /** These can take the row away, so they run once its button is done. */
        void later (std::function<void (ConvertDialog&, const Batch::Ptr&)> f) { juce::MessageManager::callAsync ([w = SafePointer<ConvertDialog> (&d), i = item, f] { if (w) { f (*w, i); w->refresh(); } }); }
        void set (const Batch::Ptr& i)
        {
            item = i; const auto st = i->state; const bool live = st == State::waiting || st == State::running, over_ = st == State::failed || st == State::stopped || st == State::skipped; const auto name = i->from.getFileName(); setTitle (name); setTooltip (st == State::failed ? i->error : i->from.getFullPathName()); hold.setVisible (live); hold.icon = i->paused ? Icon::play : Icon::pause; again.setVisible (over_); again.setEnabled (d.asking.empty()); show.setVisible (st == State::done);
            auto call = [&] (ui::Button& b, const char* what) { b.setTitle (what + name); b.setTooltip (what + name); }; call (hold, i->paused ? "Resume " : "Pause "); call (stop, live ? "Cancel " : "Remove "); call (again, "Retry "); call (show, "Show "); stop.setVisible (true); resized(); repaint();
        }
        void resized() override { auto r = getLocalBounds().withTrimmedRight (8); stop.setBounds (r.removeFromRight (26).withSizeKeepingCentre (26, 26)); r.removeFromRight (6); hold.setBounds (r.removeFromRight (56).withSizeKeepingCentre (26, 26).withRightX (r.getRight() + 56)); again.setBounds (hold.getBounds().withLeft (r.getRight()).withSizeKeepingCentre (56, 26)); show.setBounds (again.getBounds()); }
        void paint (Graphics& g) override
        {
            const auto& i = *item; const bool run = i.state == State::running, wait = Batch::held (i); auto r = getLocalBounds().withTrimmedRight (110); g.setColour (col::raised); g.fillRect (0, getHeight() - 1, getWidth(), 1); const juce::Point<float> c (20, (float) getHeight() / 2);
            const auto colour = i.state == State::done ? col::green : i.state == State::failed ? col::red : run || i.state == State::waiting ? col::brass : col::faint; if (i.state == State::done || i.state == State::failed || (run && ! i.paused && ! wait)) { g.setColour (colour); g.fillPath (hexagon (c, 8)); } else { g.setColour (colour); g.strokePath (hexagon (c, 7), juce::PathStrokeType (1.8f)); } r.removeFromLeft (38);
            if (i.state == State::done && i.result)
            {
                const auto& o = *i.result; juce::StringArray cells { o.loudness ? std::isfinite (o.loudness->integrated) ? String (o.loudness->integrated, 1) + " LUFS" : String (o.info.duration < 0.4 ? "Too short" : "Silent") : String ("-"), o.loudness && std::isfinite (o.loudness->truePeakDb) ? String (o.loudness->truePeakDb, 1) + " dBTP" : String ("-"), o.info.bitRate > 0 ? String (juce::roundToInt (o.info.bitRate / 1000.0)) + " kbps" : String ("-"), timeText ((int64) (o.info.duration * 1000), 1000, 0), File::descriptionOfSizeInBytes (o.bytes) }; const int widths[] { 92, 88, 84, 62, 76 };
                g.setFont (type (13.5f, medium)); g.setColour (col::brass); for (int k = 5; --k >= 0;) g.drawText (cells[k], r.removeFromRight (widths[k]), Just::centredRight, true); r.removeFromRight (16);
            }
            auto top = r.withTrimmedTop (7).removeFromTop (19), low = r.withTrimmedTop (26).removeFromTop (18); g.setColour (col::skin); g.setFont (type (14, semibold)); g.drawText (i.from.getFileName(), top, Just::centredLeft, true); g.setFont (type (12.5f));
            if (run && i.job)
            {
                const auto m = i.job->cancelled ? String ("Stopping") : i.paused ? String ("Paused") : wait ? String ("Waiting to go on") : i.job->message().isEmpty() ? String ("Starting") : i.job->message(); g.setColour (col::text); g.drawText (m, low.removeFromLeft (150), Just::centredLeft, true); g.drawText (String (juce::roundToInt (i.job->progress * 100)) + " %", low.removeFromRight (44), Just::centredRight); const auto b = low.toFloat().withSizeKeepingCentre ((float) low.getWidth() - 8, 9); g.setColour (col::raised); g.fillPath (slant (b, 5)); fillInlay (g, slant (b.withWidth (10 + (b.getWidth() - 10) * (float) i.job->progress.load()), 5), i.paused || wait ? col::faint : col::brass, 14, b.getTopLeft(), 0, 1, true); return;
            }
            String t; auto shade = col::dim; if (i.state == State::added) t = i.from.getParentDirectory().getFullPathName(); else if (i.state == State::waiting) t = i.paused ? "Paused before it started" : "Waiting"; else if (i.state == State::stopped) t = "Cancelled"; else if (i.state == State::skipped) t = "Left out, because the file is already there"; else if (i.state == State::failed) { t = i.error; shade = col::red.brighter (0.35f); }
            else if (i.result) { t = i.to.getFileName() + (i.result->copied ? ", copied as it is" : ""); if (i.result->clipped > 0 && ! format (i.with.sound.format).lossy) t << ", " << i.result->clipped << " samples clipped"; if (i.result->note.isNotEmpty()) t << ". " << i.result->note; } g.setColour (shade); g.drawText (t, low, Just::centredLeft, true);
        }
        ConvertDialog& d; Batch::Ptr item; ui::Button hold { Icon::pause, "Pause this file" }, stop { Icon::close, "Stop this file" }, again { "Retry" }, show { "Show" };
    };

    Session& s; Batch& q; SoundControls sound { s, q.settings.sound, true }; TagFields tags { q.settings.sound.tags, "Stays as it is", "Stays as it is" }; CoverPicker cover { q.settings.sound.cover }; Existing existing; juce::ListBox list; ui::Button addFiles { "Add files..." }, addFolder { "Add folder..." }, clear { "Clear finished", ui::Button::Style::quiet }, choose { "Choose folder..." }; Heading formatHead { "Format" }, loudHead { "Loudness and size" }, tagHead { "Tags" }, coverHead { "Artwork" }; juce::ToggleButton limit { "Limit the size of each file" }, copy { "Copy sound that would not change" }; NumberBox largest; double size = 10; Segments tagMode { { "Keep", "Change", "Remove" }, "Tags" }, coverMode { { "Keep", "Change", "Remove" }, "Artwork" }; Text note { {} }, question { {}, col::brass };
    ui::Button *go = nullptr, *shut = nullptr, *hold = nullptr, *stop = nullptr; Labels labels; juce::Rectangle<int> box, summary, where; String told, extra; /* what the last drop had besides audio */ bool over = false; int seen = -1; std::unique_ptr<juce::FileChooser> chooser; std::vector<Batch::Ptr> asking; std::vector<Target> wanted; ConvertSettings agreed; // files to start once it is clear what happens to those that are already there, and the settings the question was about

    int getNumRows() override { return (int) q.items.size(); } void paintListBoxItem (int, Graphics&, int, int, bool) override {} String getNameForRow (int i) override { return i >= 0 && i < getNumRows() ? q.items[(size_t) i]->from.getFileName() : String(); }
    juce::Component* refreshComponentForRow (int i, bool, juce::Component* old) override { std::unique_ptr<juce::Component> was (old); if (i < 0 || i >= getNumRows()) return nullptr; auto* r = dynamic_cast<Row*> (old); if (r) was.release(); else r = new Row (*this); r->set (q.items[(size_t) i]); return r; }
    void timerCallback() override { if (seen != q.version) refresh(); else if (q.count (State::running) > 0) for (int i = 0; i < getNumRows(); ++i) if (q.items[(size_t) i]->state == State::running) if (auto* c = list.getComponentForRowNumber (i)) c->repaint(); }
    bool allPaused() const { return std::none_of (q.items.begin(), q.items.end(), [] (auto& i) { return ! i->paused && (i->state == State::waiting || i->state == State::running); }); }

    void pickFolder (const String& what, std::function<void (const File&)> then) { chooser = std::make_unique<juce::FileChooser> (what, q.folder == File() ? File::getSpecialLocation (File::userMusicDirectory) : q.folder); chooser->launchAsync (Chooser::openMode | Chooser::canSelectDirectories, [w = SafePointer<ConvertDialog> (this), then] (const juce::FileChooser& c) { if (w && c.getResult() != File()) then (c.getResult()); }); }
    void take (const juce::StringArray& paths) { q.add (paths, [w = SafePointer<ConvertDialog> (this)] (int found, int others) { if (! w) return; w->extra = others ? "left out " + String (others) + (others == 1 ? " file that is" : " files that are") + " not audio" : found ? String() : String ("Nothing new was found there"); w->refresh(); }); }
    void saveIn (const File& f) { q.folder = f; s.savePrefs(); refresh(); }
    void start() { if (q.folder == File()) { pickFolder ("Choose a folder for the new files", [this] (const File& f) { saveIn (f); start(); }); return; } begin (q.all (State::added)); }
    /** Starts at once when no file is in the way, and asks otherwise. */
    void begin (const std::vector<Batch::Ptr>& which) { if (! which.empty()) ask (which, q.targets (which), q.settings, {}); }
    void ask (std::vector<Batch::Ptr> which, const std::vector<File>& files, ConvertSettings with, const String& why) { const auto to = Existing::look (files); const auto text = Existing::question (to); if (text.isEmpty()) q.start (which, to, with); else { asking = std::move (which); wanted = to; agreed = std::move (with); question.set (why + text); } refresh(); }
    void answer (Existing::Answer a)
    {
        const auto which = std::exchange (asking, {}); if (a == Existing::replace && Existing::more (wanted)) { std::vector<File> files; for (auto& t : wanted) files.push_back (t.file); ask (which, files, agreed, "Another file has turned up. "); return; }
        q.start (which, Existing::answered (wanted, a, [&] (const File& f) { return q.taken (f, which); }), agreed); refresh();
    }

    void refresh()
    {
        seen = q.version; auto& c = q.settings; const auto& f = format (c.sound.format); sound.fixedBitrate = c.megabytes <= 0; sound.refresh(); limit.setVisible (f.lossy); limit.setToggleState (c.megabytes > 0, juce::dontSendNotification); largest.setVisible (f.lossy && c.megabytes > 0); largest.setValue (size); copy.setToggleState (c.copy, juce::dontSendNotification); copy.setVisible (! c.sound.normalise); tagMode.show (c.tags); coverMode.show (c.cover); tags.show (c.tags == ConvertSettings::change); cover.setVisible (c.cover == ConvertSettings::change);
        const bool wav = c.sound.format == "wav"; note.set (wav && c.cover != ConvertSettings::drop ? "WAV files cannot hold artwork, and only the most common tags." : c.cover == ConvertSettings::change && c.sound.cover.isEmpty() ? "Until you choose a picture, each file keeps its own." : c.sound.format == "aac" && c.tags != ConvertSettings::drop ? "M4A files hold only common tags. Unusual ones are left out." : "");
        juce::StringArray t; const int n = getNumRows(), added = q.count (State::added); if (n > 0) t.add (String (n) + (n == 1 ? " file" : " files")); auto live = [this] (State st, bool paused) { return (int) std::count_if (q.items.begin(), q.items.end(), [&] (auto& i) { return i->state == st && i->paused == paused; }); }; const int held = (int) std::count_if (q.items.begin(), q.items.end(), [] (auto& i) { return Batch::held (*i); }); for (auto [k, word] : { std::pair { live (State::running, false) - held, " running" }, { live (State::waiting, false) + held, " waiting" }, { live (State::running, true) + live (State::waiting, true), " paused" } }) if (k) t.add (String (k) + word); for (auto [st, word] : { std::pair { State::done, " done" }, { State::failed, " failed" }, { State::stopped, " cancelled" }, { State::skipped, " left out" } }) if (const int k = q.count (st)) t.add (String (k) + word); if (extra.isNotEmpty()) t.add (extra); told = t.joinIntoString (", ");
        const bool ask = ! asking.empty(), busy = q.busy(); existing.setVisible (ask); question.setVisible (ask); sound.enable (! ask); tags.enable (! ask); for (auto* k : std::initializer_list<juce::Component*> { &limit, &largest, &copy, &tagMode, &coverMode, &cover }) k->setEnabled (! ask); choose.setVisible (! ask); clear.setEnabled (q.count (State::done) + q.count (State::skipped) > 0); go->setButtonText (added ? "Convert " + String (added) + (added == 1 ? " file" : " files") : String ("Convert")); go->setEnabled (added > 0 && ! ask); shut->setButtonText (ask ? "Cancel" : "Close"); shut->setTooltip (busy && ! ask ? "The files go on being converted" : ""); hold->setButtonText (busy && allPaused() ? "Resume all" : "Pause all"); hold->setEnabled (busy); stop->setEnabled (busy);
        list.setVisible (n > 0); list.updateContent(); resized(); if (auto* p = dynamic_cast<DialogFrame*> (getParentComponent())) p->refit(); repaint();
    }
};
std::unique_ptr<DialogBody> convertDialog (Session& s) { return std::make_unique<ConvertDialog> (s); }
} // namespace yosegi
