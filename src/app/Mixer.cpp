#include "Mixer.h"
#include "Timeline.h"

namespace yosegi
{
using namespace ui; using juce::Graphics; using juce::Colour; using juce::Rectangle; using Just = juce::Justification;

/* ---------- meters ---------- */
void LevelMeter::feed (Meter* m, bool alive)
{
    if (m && m->clipped.exchange (false)) clip = true; bool move = false;
    for (size_t c = 0; c < 2; ++c)
    {
        const float p = m && alive ? (float) gainToDb (m->peak[c].exchange (0)) : -90.f, r = m && alive ? (float) gainToDb (m->rms[c].load()) : -90.f, op = peak[c], orr = rms[c], oh = hold[c]; peak[c] = std::max ({ p, peak[c] - 0.9f, -90.f }); rms[c] = std::max ({ r, rms[c] - 1.4f, -90.f });
        if (peak[c] >= hold[c]) { hold[c] = peak[c]; age[c] = 0; } else if (++age[c] > 100) hold[c] = std::max (-90.f, hold[c] - 0.8f); move |= std::abs (op - peak[c]) + std::abs (orr - rms[c]) + std::abs (oh - hold[c]) > 0.05f;
    } if (move || clip) repaint();
}
void LevelMeter::paint (Graphics& g)
{
    const float w = (float) getWidth(), h = (float) getHeight(), bar = (w - 1) / 2; g.fillAll (col::edge); auto y = [h] (float db) { return 5 + (h - 5) * (1 - juce::jlimit (0.f, 1.f, (db + 60) / 66)); }; const std::tuple<float, float, Colour> zones[] { { -60.f, -18.f, col::green }, { -18.f, -6.f, Colour (0xffc3b566) }, { -6.f, 6.f, col::red } };
    for (int c = 0; c < 2; ++c)
    {
        const float x = (float) c * (bar + 1); const auto i = (size_t) c; for (auto& [lo, hi, tone] : zones) for (int k = 0; k < 2; ++k) if (const float v = k ? rms[i] : peak[i]; v > lo) { const float a = y (std::min (v, hi)); g.setColour (tone.withAlpha (k ? 1.f : 0.5f)); g.fillRect (x, a, bar, y (lo) - a); }
        if (hold[i] > -60) { g.setColour (col::skin); g.fillRect (x, y (hold[i]), bar, 1.f); } g.setColour (clip ? Colour (0xffff5a3f) : Colour (0xff2a3034)); g.fillRect (x, 0.f, bar, 4.f);
    } g.setColour (col::skin.withAlpha (0.25f)); g.fillRect (0.f, y (0), w, 1.f);
}

/* ---------- strips ---------- */
Strip::SendRow::SendRow (Session& x, String t, String b) : s (x), track (t), bus (b)
{
    knob.setSpec (-60, 12, 0, 0.5); addAndMakeVisible (knob); knob.onEdit = [this] (double v, const String& k) { s.editTrack (track, [&] (Track& q) { for (auto& e : q.sends) if (e.bus == bus) { e.db = v; return; } q.sends.push_back ({ bus, v, false }); }, k); };
}
void Strip::SendRow::resized() { knob.setBounds (getLocalBounds().removeFromRight (20).withSizeKeepingCentre (20, 20)); }
void Strip::SendRow::paint (Graphics& g) { g.setColour (on ? col::brass : col::faint); g.fillEllipse (2, (float) getHeight() / 2 - 2.5f, 5, 5); g.setColour (on ? col::text : col::dim); g.setFont (type (11.5f)); g.drawText (name + (pre ? " (pre)" : ""), 10, 0, getWidth() - 32, getHeight(), Just::centredLeft, true); }
void Strip::SendRow::mouseUp (const juce::MouseEvent& e)
{
    auto toggle = [this] { s.editTrack (track, [&] (Track& q) { const auto n = q.sends.size(); std::erase_if (q.sends, [&] (auto& x) { return x.bus == bus; }); if (q.sends.size() == n) q.sends.push_back ({ bus, 0, false }); }); }; if (! e.mods.isPopupMenu()) { toggle(); return; }
    juce::PopupMenu m; item (m, on ? "Remove send" : "Add send", toggle); item (m, "Before the fader", [this] { s.editTrack (track, [&] (Track& q) { for (auto& x : q.sends) if (x.bus == bus) x.preFader = ! x.preFader; }); }, on, {}, pre); showMenu (m);
}

Strip::Strip (Session& x, const String& i) : id (i), s (x)
{
    kind = i == "master" ? Track::Kind::master : s.project().track (i)->kind; for (auto* c : std::initializer_list<juce::Component*> { &fader, &db, &meter, &out }) addAndMakeVisible (c); if (kind != Track::Kind::master) for (auto* c : std::initializer_list<juce::Component*> { &pan, &mute, &solo }) addAndMakeVisible (c);
    pan.setSpec (-100, 100, 0, 1); fader.setSpec (-60, 12, 0, 0.1); db.setRange (-60, 12, 1, "dB"); mute.onColour = col::red; pan.onEdit = [this] (double v, const String& k) { s.editTrack (id, [v] (Track& t) { t.pan = v / 100; }, k); }; fader.onEdit = [this] (double v, const String& k) { s.editTrack (id, [v] (Track& t) { t.volumeDb = v <= -60 ? -120 : v; }, k); }; db.onValue = [this] (double v) { s.editTrack (id, [v] (Track& t) { t.volumeDb = v; }); };
    mute.onClick = [this] { s.editTrack (id, [] (Track& t) { t.mute = ! t.mute; }); }; solo.onClick = [this] { s.editTrack (id, [] (Track& t) { t.solo = ! t.solo; }); };
    out.onClick = [this]
    {
        s.selectTrack (id); if (kind == Track::Kind::master) return; juce::PopupMenu m; const auto* t = s.project().track (id); item (m, "Master", [this] { s.editTrack (id, [] (Track& q) { q.output.clear(); }); }, true, {}, t->output.isEmpty()); for (auto& b : s.project().tracks) if (b->kind == Track::Kind::bus && b->id != id) item (m, b->name, [this, o = b->id] { s.editTrack (id, [o] (Track& q) { q.output = o; }); }, ! s.project().wouldLoop (id, b->id), {}, t->output == b->id);
        m.addSeparator(); item (m, "New bus", [this] { auto b = makeTrack ("Bus", (int) s.project().tracks.size(), Track::Kind::bus); s.edit ([&] (Project& p) { p.add (b); p.edit (id)->output = b.id; }); }); showMenu (m, &out);
    }; refresh();
}
void Strip::refresh()
{
    const auto* t = s.project().track (id); if (! t) return; name = t->name; colour = kind == Track::Kind::master ? col::skin : Colour (t->colour); selected = s.track == id; pan.show (t->pan * 100); fader.show (std::max (-60.0, t->volumeDb)); db.setValue (std::max (-60.0, t->volumeDb)); if (t->volumeDb <= -60 && ! db.isBeingEdited()) db.setText ("Off", juce::dontSendNotification); mute.on (t->mute); solo.on (t->solo);
    const int p = juce::roundToInt (t->pan * 100); panText = p == 0 ? "Centre" : String (std::abs (p)) + (p < 0 ? " L" : " R"); mute.setTitle ("Mute " + name); solo.setTitle ("Solo " + name); fader.setTitle (name + " volume"); db.setTitle (name + " volume in dB"); pan.setTitle (name + " pan"); const auto* o = t->output.isEmpty() ? nullptr : s.project().track (t->output); out.setButtonText (kind == Track::Kind::master ? String ((int) t->effects.size()) + (t->effects.size() == 1 ? " effect" : " effects") : o ? o->name : "Master"); out.setTooltip (kind == Track::Kind::master ? "Show master effects" : "Where this track goes");
    std::vector<const Track*> buses; if (kind != Track::Kind::master) for (auto& b : s.project().tracks) if (b->kind == Track::Kind::bus && b->id != id && ! s.project().wouldLoop (id, b->id)) buses.push_back (b.get()); bool same = (int) buses.size() == sends.size(); for (int i = 0; same && i < sends.size(); ++i) same = sends[i]->bus == buses[(size_t) i]->id; if (! same) { sends.clear(); for (auto* b : buses) addAndMakeVisible (sends.add (new SendRow (s, id, b->id))); resized(); }
    for (int i = 0; i < sends.size(); ++i) { auto& r = *sends[i]; r.name = buses[(size_t) i]->name; r.on = r.pre = false; double v = 0; for (auto& e : t->sends) if (e.bus == r.bus) { r.on = true; r.pre = e.preFader; v = e.db; } r.knob.setVisible (r.on); r.knob.show (v); r.knob.setTitle (name + " send to " + r.name); r.repaint(); } repaint();
}
void Strip::resized()
{
    auto r = getLocalBounds().reduced (6, 0).withTrimmedTop (5).withTrimmedBottom (6); r.removeFromTop (18); if (kind != Track::Kind::master) { auto a = r.removeFromTop (34); pan.setBounds (a.removeFromLeft (34)); auto b = a.withTrimmedLeft (6); b.removeFromTop (17); r.removeFromTop (3); auto c = r.removeFromTop (20); mute.setBounds (c.removeFromLeft (c.getWidth() / 2 - 2)); c.removeFromLeft (4); solo.setBounds (c); r.removeFromTop (4); }
    out.setBounds (r.removeFromTop (20)); r.removeFromTop (4); db.setBounds (r.removeFromBottom (20)); r.removeFromBottom (4); for (auto* q : sends) if (r.getHeight() > 90) { q->setVisible (true); q->setBounds (r.removeFromTop (20)); } else q->setVisible (false); auto m = r.withSizeKeepingCentre (46, r.getHeight()); fader.setBounds (m.removeFromLeft (26)); m.removeFromLeft (4); meter.setBounds (m.removeFromLeft (15));
}
void Strip::paint (Graphics& g)
{
    g.fillAll (selected ? col::raised : col::base); g.setColour (colour); g.fillRect (0, 0, getWidth(), 3); g.setColour (col::edge); g.fillRect (getWidth() - 1, 0, 1, getHeight()); g.setColour (selected ? col::skin : col::text); g.setFont (type (13, selected ? medium : regular)); g.drawText (name, 5, 5, getWidth() - 10, 18, Just::centred, true); if (kind != Track::Kind::master) { g.setColour (col::dim); g.setFont (type (12)); g.drawText (panText, 46, 23, getWidth() - 50, 34, Just::centredLeft, true); }
}
void Strip::tick() { meter.feed (s.audio.engine().meter (id), s.playing() || s.audio.player().monitoring); }

/* ---------- master ---------- */
MasterView::MasterView (Session& x) : s (x) { addAndMakeVisible (reset); reset.setTooltip ("Start measuring loudness again"); reset.onClick = [this] { const juce::ScopedLock sl (s.audio.devices.getAudioCallbackLock()); s.audio.engine().loudness.reset(); }; setTitle ("Master loudness and spectrum"); }
void MasterView::resized() { auto r = getLocalBounds().reduced (10, 8); auto b = r.removeFromBottom (40); reset.setBounds (b.removeFromRight (58).withSizeKeepingCentre (58, 24)); graph = r.withTrimmedBottom (4); }
void MasterView::tick()
{
    if (++count % 2) return; spectrum.update (s.audio.engine().masterTap, s.playing()); auto& l = s.audio.engine().loudness; auto show = [] (double v) { return std::isfinite (v) && v > -99 ? String (v, 1) : String ("-"); }; if (count % 12 == 0) values = { show (l.momentary), show (l.shortTerm), show (l.integrated()), show (gainToDb (l.truePeak)), l.clipped > 0 ? String (l.clipped.load()) : String() }; repaint();
}
void MasterView::paint (Graphics& g)
{
    g.fillAll (col::base); const auto r = graph.toFloat(); g.setColour (col::well); g.fillRect (r); { juce::Graphics::ScopedSaveState st (g); g.reduceClipRegion (graph); LiveSpectrum::grid (g, r, 25, 20000); g.setColour (col::brass.withAlpha (0.28f)); g.fillPath (spectrum.trace (false, r, s.project().sampleRate, 25, 20000, -90, true)); g.setColour (col::skin.withAlpha (0.55f)); g.strokePath (spectrum.trace (true, r, s.project().sampleRate, 25, 20000, -90, false), juce::PathStrokeType (1)); if (values[4].isNotEmpty()) { g.setColour (col::red); g.setFont (type (12, medium)); g.drawText (values[4] + " samples clipped", graph.reduced (6, 4), Just::topRight); } }
    auto b = getLocalBounds().reduced (10, 8).removeFromBottom (40); b.removeFromRight (64); const char* names[] { "Momentary", "Short", "Integrated", "Peak dBTP" }; const int w = b.getWidth() / 4; for (size_t i = 0; i < 4; ++i) { auto c = b.removeFromLeft (w); g.setColour (col::dim); g.setFont (type (12)); g.drawText (names[i], c.removeFromTop (18), Just::bottomLeft, true); g.setColour (i == 3 && values[3].getFloatValue() > 0 ? col::red : col::skin); g.setFont (type (17, medium)); g.drawText (values[i].isEmpty() ? "-" : values[i], c, Just::centredLeft); }
}

/* ---------- mixer ---------- */
Mixer::Mixer (Session& x) : s (x), master (x, "master"), info (x), frames (this, [this] { ++count; if (count % 2 == 0) { for (auto* q : strips) q->tick(); master.tick(); } info.tick(); }) { addAndMakeVisible (view); view.setViewedComponent (&row, false); view.setScrollBarsShown (false, true); addAndMakeVisible (master); addAndMakeVisible (info); s.add (this); layout(); }
void Mixer::sessionChanged (int what) { if (what & (projectChange | selectionChange)) { layout(); for (auto* q : strips) q->refresh(); master.refresh(); } }
void Mixer::layout()
{
    const auto& t = s.project().tracks; bool same = strips.size() == (int) t.size(); for (int i = 0; same && i < strips.size(); ++i) same = strips[i]->id == t[(size_t) i]->id; if (! same) { juce::OwnedArray<Strip> next; for (auto& q : t) { Strip* keep = nullptr; for (int i = 0; i < strips.size(); ++i) if (strips[i]->id == q->id) { keep = strips.removeAndReturn (i); break; } next.add (keep ? keep : new Strip (s, q->id)); row.addAndMakeVisible (next.getLast()); } strips.swapWith (next); }
    constexpr int w = 92; const int bar = strips.size() * w > view.getWidth() ? 10 : 0; row.setSize (std::max (1, strips.size() * w), std::max (1, view.getHeight() - bar)); for (int i = 0; i < strips.size(); ++i) strips[i]->setBounds (i * w, 0, w, row.getHeight());
}
void Mixer::resized() { auto r = getLocalBounds(); info.setBounds (r.removeFromRight (std::min (340, getWidth() / 3))); master.setBounds (r.removeFromRight (104)); view.setBounds (r.withTrimmedRight (3)); layout(); }

/* ---------- transport ---------- */
Transport::Transport (Session& x) : s (x), frames (this, [this] { tick(); })
{
    for (auto* c : std::initializer_list<juce::Component*> { &start, &playButton, &record, &loop, &click, &tap, &beatOne, &compare, &bpm, &bar }) addAndMakeVisible (c); start.onClick = [this] { s.seek (0); }; playButton.onClick = [this] { s.togglePlay(); }; record.onClick = [this] { s.toggleRecord(); }; record.onColour = col::red; loop.onClick = [this] { s.toggleLoop(); }; click.onClick = [this] { s.audio.metronome = ! s.audio.metronome; sessionChanged (playChange); if (s.audio.metronome && s.project().bpm <= 0) s.say ("Set a tempo to hear the metronome"); };
    compare.onPick = [this] (int i) { s.setOriginal (i == 0); }; compare.setTooltip ("Compare with the recordings before effects (A)"); bpm.setTitle ("Tempo"); bpm.setRange (0, 400, 2, "BPM"); bpm.onValue = [this] (double v) { s.edit ([v] (Project& p) { p.bpm = v; }); }; bar.setTitle ("Beats in a bar"); bar.setRange (1, 32, 0, "/ bar"); bar.onValue = [this] (double v) { s.edit ([v] (Project& p) { p.beatsPerBar = (int) v; }); };
    tap.setTooltip ("Tap along to set the tempo (T)"); tap.onClick = [this] { s.tapTempo(); }; beatOne.setTooltip ("Put the first beat of a bar at the playhead"); beatOne.onClick = [this] { s.edit ([f = s.audio.heard()] (Project& p) { p.beatOffset = f; }); }; s.add (this); sessionChanged (everything);
}
void Transport::sessionChanged (int what) { if (! (what & (projectChange | playChange | viewChange | selectionChange))) return; const auto& p = s.project(); playButton.icon = s.playing() ? Icon::pause : Icon::play; playButton.on (s.playing()); playButton.repaint(); record.on (s.audio.recording()); loop.on (p.loop); click.on (s.audio.metronome); compare.show (s.original() ? 0 : 1); bpm.setValue (p.bpm); bar.setValue (p.beatsPerBar); repaint (info); }
void Transport::tick() { const auto f = s.audio.heard(); const auto& p = s.project(); auto t = timeText (f, p.sampleRate); String b; if (p.bpm > 0) { const double k = (double) (f - p.beatOffset) * p.bpm / 60 / p.sampleRate; const auto n = (int64) std::floor (k); if (n >= 0) b << n / p.beatsPerBar + 1 << "." << n % p.beatsPerBar + 1; } if (t != time || b != position) { time = t; position = b; repaint (clock); repaint (barText); } }
void Transport::resized()
{
    auto r = getLocalBounds().reduced (10, 5); auto put = [&r] (juce::Component& c, int w, int h = 26) { c.setBounds (r.removeFromLeft (w).withSizeKeepingCentre (w, h)); r.removeFromLeft (5); }; put (start, 28); put (playButton, 42, 30); put (record, 28); put (loop, 28); put (click, 28); r.removeFromLeft (6); clock = r.removeFromLeft (118); barText = r.removeFromLeft (52); r.removeFromLeft (8); put (compare, 150, 24); r.removeFromLeft (12); tempoText = r.removeFromLeft (44); put (bpm, 82, 22); put (bar, 56, 22); put (tap, 38, 24); put (beatOne, 76, 24); info = r;
}
void Transport::paint (Graphics& g)
{
    g.fillAll (col::raised); g.setColour (col::edge); g.fillRect (0, getHeight() - 1, getWidth(), 1); g.setColour (s.audio.recording() ? col::red : col::skin); g.setFont (type (23, medium)); g.drawText (time, clock, Just::centredLeft); g.setColour (col::dim); g.setFont (type (15)); g.drawText (position, barText, Just::centredLeft); g.setFont (type()); g.drawText ("Tempo", tempoText, Just::centredLeft);
    const auto& p = s.project(); String t = String (p.sampleRate / 1000.0, p.sampleRate % 1000 ? 1 : 0) + " kHz"; if (s.range) t = timeText (s.range->start, p.sampleRate) + " to " + timeText (s.range->end, p.sampleRate) + ", " + String ((double) (s.range->end - s.range->start) / p.sampleRate, 3) + " s    " + t; g.drawText (t, info, Just::centredRight, true);
}
} // namespace yosegi
