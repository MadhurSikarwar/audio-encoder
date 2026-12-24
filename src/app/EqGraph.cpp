#include "EqGraph.h"
#include "Timeline.h"
#include "core/Filters.h"

namespace yosegi
{
using namespace ui; using juce::Graphics; using juce::Colour; using juce::MouseEvent; using Just = juce::Justification;

Colour bandColour (int i) { return Colour (woodColour (i)); }
static const BandType types[] { BandType::bell, BandType::lowShelf, BandType::highShelf, BandType::highPass, BandType::lowPass, BandType::bandPass, BandType::bandStop, BandType::notch };

EqGraph::Row::Row (EqGraph& o, int i) : owner (o), id (i)
{
    for (auto* c : std::initializer_list<juce::Component*> { &type, &freq, &gain, &q, &slope, &close }) addAndMakeVisible (c); juce::StringArray n; for (auto t : types) n.add (bandLabel (t)); type.setItems (n); slope.setItems ({ "12 dB", "24 dB", "48 dB" }); freq.setRange (lo, hi, 0, "Hz"); gain.setRange (-range, range, 1, "dB"); q.setRange (0.1, 40, 2, "Q");
    type.onChange = [this] { owner.change (id, [k = types[type.index()]] (Band& b) { if (b.type == k) return; const auto n = makeBand (k, b.freq, b.gain); b.type = k; b.q = n.q; }); }; slope.onChange = [this] { owner.change (id, [v = 12 << slope.index()] (Band& b) { b.slope = v; }); }; freq.onValue = [this] (double v) { owner.change (id, [v] (Band& b) { b.freq = v; }); }; gain.onValue = [this] (double v) { owner.change (id, [v] (Band& b) { b.gain = v; }); }; q.onValue = [this] (double v) { owner.change (id, [v] (Band& b) { b.q = v; }); }; close.onClick = [this] { owner.remove (id); };
}
void EqGraph::Row::show (const Band& b, int i)
{
    index = i; on = b.on; kind = b.type; type.show ((int) (std::find (std::begin (types), std::end (types), b.type) - types)); freq.setRange (lo, hi, b.freq < 100 ? 1 : 0, "Hz"); freq.setValue (b.freq); gain.setValue (b.gain); q.setValue (b.q); slope.show (b.slope <= 12 ? 0 : b.slope <= 24 ? 1 : 2); const bool pass = b.type == BandType::highPass || b.type == BandType::lowPass; gain.setVisible (hasGain (b.type)); slope.setVisible (pass); q.setVisible (! pass || b.slope <= 12);
    const auto n = "Band " + String (i + 1) + " "; type.setTitle (n + "type"); freq.setTitle (n + "frequency"); gain.setTitle (n + "gain"); q.setTitle (n + "Q"); slope.setTitle (n + "slope"); repaint();
}
void EqGraph::Row::resized() { auto r = getLocalBounds().reduced (0, 1); r.removeFromLeft (20); close.setBounds (r.removeFromRight (20)); slope.setTooltip ("Steepness in dB per octave"); const int w = (r.getWidth() - 92) / 3; type.setBounds (r.removeFromLeft (88)); r.removeFromLeft (4); freq.setBounds (r.removeFromLeft (w).reduced (2, 0)); auto m = r.removeFromLeft (w).reduced (2, 0); gain.setBounds (m); slope.setBounds (m); q.setBounds (r.reduced (2, 0)); }
void EqGraph::Row::paint (Graphics& g) { if (owner.selected == id) { g.setColour (col::raised); g.fillRect (getLocalBounds()); } const juce::Rectangle<float> d (5, (float) getHeight() / 2 - 5, 10, 10); g.setColour (on ? bandColour (index) : col::faint); const auto hex = hexagon (d.getCentre(), 8.5f); if (on) g.fillPath (hex); else g.strokePath (hexagon (d.getCentre(), 7.5f), juce::PathStrokeType (1.5f)); g.setColour (on ? col::ink : col::dim); g.setFont (ui::type (10.5f, semibold)); g.drawText (String (index + 1), d.expanded (4), Just::centred); }

EqGraph::EqGraph (Session& x, const String& t, const String& f) : s (x), track (t), fx (f), frames (this, [this] { if (++count % 2 == 0 && isShowing()) { spectrum.update (track == "master" ? s.audio.engine().masterTap : s.audio.engine().trackTap, s.playing()); repaint (area().toNearestInt()); } })
{
    for (auto* c : std::initializer_list<juce::Component*> { &where, &move, &threshold }) addChildComponent (c); where.onPick = [this] (int i) { change (selected, [i] (Band& b) { b.channel = i; }); }; where.setTooltip ("Work on the whole signal, its middle, its sides, or one channel"); move.slider.setTooltip ("How far the gain moves while this range is loud. 0 keeps the band still."); move.onEdit = [this] (double v, const String& k) { change (selected, [v] (Band& b) { b.move = v; }, k); }; threshold.onEdit = [this] (double v, const String& k) { change (selected, [v] (Band& b) { b.threshold = v; }, k); };
    addAndMakeVisible (add); add.onClick = [this] { create (BandType::bell, 1000, 0); }; setTitle ("Equaliser response"); setTooltip ("Drag a point to set frequency and gain. Scroll to set Q. Double-click to add a band."); refresh();
}
const Effect* EqGraph::effect() const { if (auto* all = s.project().effectsOf (track)) for (auto& e : *all) if (e.id == fx) return &e; return nullptr; }
int EqGraph::idealHeight() const { return graphHeight + 6 + rows.size() * 24 + 28 + (chosen() ? detailHeight : 0); }
const Band* EqGraph::chosen() const { if (auto* e = effect()) for (auto& b : e->bands) if (b.id == selected) return &b; return nullptr; }
float EqGraph::bandMove (int i) const { auto* p = s.playing() ? s.audio.engine().processor (fx) : nullptr; return p ? p->bandMove (i) : 0.f; }
void EqGraph::showDetail()
{
    const auto* b = chosen(); const bool can = b && hasGain (b->type); where.setVisible (b != nullptr); move.setVisible (b != nullptr); threshold.setVisible (b != nullptr); if (! b) return; where.show (b->channel); move.show (b->move); move.setEnabled (can); threshold.show (b->threshold); threshold.setEnabled (can && b->move != 0); const float dim = can ? 1.f : 0.45f; move.setAlpha (dim); threshold.setAlpha (can && b->move != 0 ? 1.f : 0.45f);
}
void EqGraph::refresh()
{
    const auto* e = effect(); if (! e) return; bool same = rows.size() == (int) e->bands.size(); for (int i = 0; same && i < rows.size(); ++i) same = rows[i]->id == e->bands[(size_t) i].id; if (! same) { rows.clear(); for (auto& b : e->bands) addAndMakeVisible (rows.add (new Row (*this, b.id))); if (onHeight) onHeight(); resized(); } for (int i = 0; i < rows.size(); ++i) rows[i]->show (e->bands[(size_t) i], i); showDetail(); repaint();
}
void EqGraph::resized() { auto r = getLocalBounds().withTrimmedTop (graphHeight + 6); for (auto* q : rows) q->setBounds (r.removeFromTop (24)); if (chosen()) { auto d = r.removeFromTop (detailHeight).withTrimmedTop (4); auto w = d.removeFromTop (26); w.removeFromLeft (92); where.setBounds (w.reduced (0, 2)); move.setBounds (d.removeFromTop (24)); threshold.setBounds (d.removeFromTop (24)); } add.setBounds (r.removeFromTop (26).removeFromLeft (80)); showDetail(); }
juce::Point<float> EqGraph::point (const Band& b) const { const auto a = area(); return { (float) (std::log (b.freq / lo) / std::log (hi / lo)) * a.getWidth(), (float) (a.getHeight() / 2 - (hasGain (b.type) ? b.gain : 0) / range * (a.getHeight() / 2 - 8)) }; }
double EqGraph::freqAt (float x) const { return lo * std::pow (hi / lo, juce::jlimit (0.0, 1.0, (double) x / getWidth())); }
double EqGraph::gainAt (float y) const { return juce::jlimit (-range, range, (graphHeight / 2.0 - y) / (graphHeight / 2.0 - 8) * range); }
int EqGraph::bandAt (juce::Point<float> p) const { int best = 0; float d = 13; if (auto* e = effect()) for (auto& b : e->bands) if (const float q = point (b).getDistanceFrom (p); q < d) { d = q; best = b.id; } return best; }
void EqGraph::pick (int id) { if (selected == id) return; const bool had = chosen() != nullptr; selected = id; if (had != (chosen() != nullptr)) { if (onHeight) onHeight(); resized(); } showDetail(); repaint(); for (auto* r : rows) r->repaint(); }
void EqGraph::change (int id, const std::function<void (Band&)>& f, const String& k) { s.editEffect (track, fx, [&] (Effect& e) { for (auto& b : e.bands) if (b.id == id) f (b); }, k); }
void EqGraph::create (BandType t, double f, double g) { const auto b = makeBand (t, std::round (f), hasGain (t) ? std::round (g) : 0); if (rows.size() >= maxBands) { s.say ("An EQ holds " + String (maxBands) + " bands. Add a second EQ for more."); return; } selected = b.id; s.editEffect (track, fx, [&] (Effect& e) { e.bands.push_back (b); }); }
void EqGraph::remove (int id)
{
    // Curves are named by the band's number, so those of later bands move down by one.
    if (! s.project().track (track)) { s.editEffect (track, fx, [id] (Effect& e) { std::erase_if (e.bands, [id] (auto& b) { return b.id == id; }); }); return; }
    s.editTrack (track, [&] (Track& t) { for (auto& e : t.effects) { if (e.id != fx) continue; int at = -1; for (int i = 0; i < (int) e.bands.size(); ++i) if (e.bands[(size_t) i].id == id) at = i; if (at < 0) return; e.bands.erase (e.bands.begin() + at); const auto name = [&] (int i) { return "fx:" + fx + ":band" + String (i) + "."; }; std::erase_if (t.lanes, [&] (auto& l) { return l.target.startsWith (name (at)); }); for (int i = at + 1; i <= (int) e.bands.size(); ++i) for (auto& l : t.lanes) if (l.target.startsWith (name (i))) l.target = name (i - 1) + l.target.fromLastOccurrenceOf (".", false, false); } });
}
String EqGraph::lane (int id, const char* what) const { if (auto* e = effect()) for (int i = 0; i < (int) e->bands.size(); ++i) if (e->bands[(size_t) i].id == id) return "fx:" + fx + ":band" + String (i) + "." + what; return {}; }

void EqGraph::paint (Graphics& g)
{
    const auto* e = effect(); if (! e) return; if (chosen()) { g.setColour (col::dim); g.setFont (ui::type()); g.drawText ("Works on", 0, where.getY(), 88, where.getHeight(), Just::centredLeft); } const auto a = area(); const double sr = s.project().sampleRate; juce::Graphics::ScopedSaveState st (g); g.reduceClipRegion (a.toNearestInt()); g.fillAll (col::well); LiveSpectrum::grid (g, a, lo, hi); auto y = [&] (double db) { return (float) (a.getHeight() / 2 - db / range * (a.getHeight() / 2 - 8)); };
    for (int d : { -12, 0, 12 }) { g.setColour (d ? col::line.withAlpha (0.6f) : col::frame); g.fillRect (0.f, y (d), a.getWidth(), 1.f); g.setColour (col::dim); g.drawText ((d > 0 ? "+" : "") + String (d), 3, (int) y (d) - 14, 30, 13, Just::centredLeft); } g.setColour (col::skin.withAlpha (0.1f)); g.fillPath (spectrum.trace (false, a, sr, lo, hi, -90, true));
    std::vector<std::pair<Sections, int>> on; for (int i = 0; i < (int) e->bands.size(); ++i) if (e->bands[(size_t) i].on) { auto now = e->bands[(size_t) i]; if (now.move != 0) now.gain += bandMove (i); on.emplace_back (designBand (now, sr), i); } juce::Path sum, one; int chosen = -1; for (int i = 0; i < (int) e->bands.size(); ++i) if (e->bands[(size_t) i].id == selected) chosen = i;
    for (int px = 0; px <= getWidth(); px += 2) { const double f = std::min (freqAt ((float) px), sr * 0.499); double db = e->get ("output"), only = 0; for (auto& [c, i] : on) { const double v = responseDb (c, f, sr); db += v; if (i == chosen) only = v; } const float Y = juce::jlimit (-6.f, a.getHeight() + 6, y (db)), Z = juce::jlimit (-6.f, a.getHeight() + 6, y (only)); if (px) { sum.lineTo ((float) px, Y); one.lineTo ((float) px, Z); } else { sum.startNewSubPath (0, Y); one.startNewSubPath (0, Z); } }
    if (chosen >= 0) { one.lineTo (a.getWidth() + 2, y (0)); one.lineTo (0, y (0)); one.closeSubPath(); fillInlay (g, one, bandColour (chosen), 20, {}, 0.12f, 0.8f, true); } g.setColour (e->bypass ? col::faint : col::brass); { juce::Path under (sum); under.lineTo (a.getWidth() + 2, y (0)); under.lineTo (0, y (0)); under.closeSubPath(); g.setColour ((e->bypass ? col::faint : col::brass).withAlpha (0.14f)); g.fillPath (under); g.setColour (e->bypass ? col::faint : col::brass); } g.strokePath (sum, juce::PathStrokeType (2.4f, juce::PathStrokeType::curved));
    for (int i = 0; i < (int) e->bands.size(); ++i)
    {
        const auto& b = e->bands[(size_t) i]; const bool me = b.id == selected; const auto c = point (b); const float r = me ? 11.f : 9.f;
        // A dynamic band shows how far it may move, and where it is now.
        if (b.on && b.move != 0 && hasGain (b.type)) { auto to = b; to.gain = juce::jlimit (-range, range, b.gain + b.move); const float end = point (to).y, live = juce::jlimit (6.f, a.getHeight() - 6, y (b.gain + bandMove (i))); g.setColour (bandColour (i)); g.fillRect (juce::Rectangle<float>::leftTopRightBottom (c.x - 1.5f, std::min (c.y, end), c.x + 1.5f, std::max (c.y, end))); g.fillRect (c.x - 8, end - 1.5f, 16.f, 3.f); g.setColour (col::skin); g.fillRect (c.x - 6, live - 1, 12.f, 2.f); } g.setColour (me ? col::skin : col::edge); g.fillPath (hexagon (c, r + 2)); g.setColour (b.on ? bandColour (i) : col::frame); g.fillPath (hexagon (c, r)); g.setColour (b.on ? col::ink : col::text); g.setFont (type (11, semibold)); g.drawText (String (i + 1), juce::Rectangle<float> (22, 16).withCentre (c), Just::centred); if (b.channel) { g.setColour (col::skin); g.drawText (channelLabel (b.channel), juce::Rectangle<float> (40, 14).withCentre (c.translated (0, c.y > 26 ? -19.f : 19.f)), Just::centred); }
    }
}
void EqGraph::mouseDown (const MouseEvent& e)
{
    if (e.y > graphHeight) return; const int id = bandAt (e.position); if (e.mods.isPopupMenu())
    {
        pick (id); juce::PopupMenu m; const Band* b = nullptr; if (auto* x = effect()) for (auto& q : x->bands) if (q.id == id) b = &q; const double f = freqAt (e.position.x), g = gainAt (e.position.y);
        if (b) { for (auto t : types) item (m, bandLabel (t), [this, id, t] { change (id, [t] (Band& q) { q.type = t; q.q = makeBand (t, 100).q; }); }, true, {}, b->type == t); m.addSeparator(); for (auto* w : { "freq", "gain", "q" }) if (std::strcmp (w, "gain") != 0 || hasGain (b->type)) { const auto l = lane (id, w); item (m, "Automate " + String (std::strcmp (w, "freq") == 0 ? "frequency" : std::strcmp (w, "q") == 0 ? "Q" : "gain"), [this, l] { s.showLane (track, l); if (! s.automated (track, l)) if (const auto i = s.lane (track, l)) s.writeLane (track, l, i->value, "new"); }, track != "master" && s.project().track (track), {}, s.automated (track, l)); } m.addSeparator(); item (m, b->on ? "Turn band off" : "Turn band on", [this, id] { change (id, [] (Band& q) { q.on = ! q.on; }); }); item (m, "Remove band", [this, id] { remove (id); }, true, {}, false, true); }
        else for (auto t : types) item (m, "Add " + String (bandLabel (t)).toLowerCase(), [this, t, f, g] { create (t, f, g); }); showMenu (m); return;
    } pick (id); ++dragId; last = e.position; for (auto& b : effect()->bands) if (b.id == id) { const auto p = point (b); dragX = p.x; dragY = p.y; }
}
void EqGraph::mouseDrag (const MouseEvent& e)
{
    if (! selected || e.mods.isPopupMenu() || e.getMouseDownY() > graphHeight || ! bandAt (juce::Point<float> ((float) dragX, (float) dragY))) return; const double k = e.mods.isShiftDown() ? 0.15 : 1; dragX = juce::jlimit (0.0, (double) getWidth(), dragX + (e.position.x - last.x) * k); dragY = juce::jlimit (0.0, (double) graphHeight, dragY + (e.position.y - last.y) * k); last = e.position; const double f = freqAt ((float) dragX), g = gainAt ((float) dragY);
    const auto key = "drageq" + String (dragId); const auto fl = lane (selected, "freq"), gl = lane (selected, "gain"); const bool af = s.automated (track, fl), ag = s.automated (track, gl); if (af) s.writeLane (track, fl, std::round (f), key); if (ag) s.writeLane (track, gl, std::round (g * 10) / 10, key);
    if (! af || ! ag) change (selected, [f, g, af, ag] (Band& b) { if (! af) b.freq = f < 200 ? std::round (f * 10) / 10 : std::round (f); if (! ag && hasGain (b.type)) b.gain = std::round (g * 10) / 10; }, key);
}
void EqGraph::mouseDoubleClick (const MouseEvent& e) { if (e.y > graphHeight) return; if (const int id = bandAt (e.position)) change (id, [] (Band& b) { b.gain = 0; }); else create (BandType::bell, freqAt (e.position.x), gainAt (e.position.y)); }
void EqGraph::mouseWheelMove (const MouseEvent& e, const juce::MouseWheelDetails& w) { const int id = e.y > graphHeight ? 0 : bandAt (e.position); if (! id) { Component::mouseWheelMove (e, w); return; } change (id, [k = std::exp (w.deltaY * 0.9)] (Band& b) { b.q = juce::jlimit (0.1, 40.0, std::round (b.q * k * 100) / 100); }, "eqq"); }
} // namespace yosegi
