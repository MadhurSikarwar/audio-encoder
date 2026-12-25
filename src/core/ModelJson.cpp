#include "Automation.h"

namespace yosegi
{
namespace
{
struct Obj
{
    juce::DynamicObject::Ptr o = new juce::DynamicObject();
    template <typename T> Obj& operator() (const char* k, const T& v) { o->setProperty (k, var (v)); return *this; }
    operator var() const { return var (o.get()); }
};
template <typename V, typename F> var list (const V& v, F f) { juce::Array<var> a; for (auto& x : v) a.add (f (x)); return a; }
template <typename E> E pick (const var& v, E last, E def = {}) { const int i = v.isVoid() ? (int) def : (int) v; return i >= 0 && i <= (int) last ? (E) i : def; }

double num (const var& v, const char* k, double def) { auto& x = v[k]; if (x.isVoid()) return def; const double d = x; return std::isfinite (d) ? d : def; }
int64 frames (const var& v, const char* k) { return std::max<int64> (0, (int64) v[k]); }
bool flag (const var& v, const char* k, bool def = false) { return v[k].isVoid() ? def : (bool) v[k]; }

var toVar (const Source& s) { return Obj() ("path", s.path) ("frames", s.frames) ("channels", s.channels); }
Source source (const var& v) { return { v["path"].toString(), frames (v, "frames"), juce::jlimit (1, 2, (int) v["channels"]) }; }

var toVar (const Effect& e)
{
    Obj p; for (size_t i = 0; i < e.params.size(); ++i) p (spec (e.type).params[i].key, e.params[i]);
    Obj o; o ("id", e.id) ("type", String (spec (e.type).key)) ("bypass", e.bypass) ("params", (var) p);
    if (! e.bands.empty()) o ("bands", list (e.bands, [] (auto& b) -> var { return Obj() ("type", (int) b.type) ("freq", b.freq) ("gain", b.gain) ("q", b.q) ("slope", b.slope) ("on", b.on) ("channel", b.channel) ("move", b.move) ("threshold", b.threshold); }));
    if (e.noise) o ("noise", juce::Base64::toBase64 (e.noise->data(), e.noise->size() * sizeof (float)));
    if (e.type == FxType::plugin) o ("pluginName", e.pluginName) ("plugin", e.plugin) ("state", e.state);
    if (e.impulse.frames > 0) o ("impulse", toVar (e.impulse)) ("impulsePath", e.impulsePath);
    if (e.sidechain.isNotEmpty()) o ("sidechain", e.sidechain);
    return o;
}

std::optional<Effect> effect (const var& v)
{
    const auto key = v["type"].toString();
    for (auto& s : allSpecs())
    {
        if (key != s.key) continue;
        auto e = makeEffect (s.type); if (v["id"].toString().isNotEmpty()) e.id = v["id"].toString(); e.bypass = flag (v, "bypass");
        for (size_t i = 0; i < s.params.size(); ++i) e.params[i] = juce::jlimit (s.params[i].min, s.params[i].max, num (v["params"], s.params[i].key, s.params[i].def));
        if (auto* b = v["bands"].getArray())
        {
            e.bands.clear();
            for (auto& x : *b) { auto n = makeBand (pick (x["type"], BandType::notch), juce::jlimit (10.0, 96000.0, num (x, "freq", 1000)), juce::jlimit (-36.0, 36.0, num (x, "gain", 0)), juce::jlimit (0.05, 60.0, num (x, "q", 1))); n.slope = (int) num (x, "slope", 24); n.on = flag (x, "on", true); n.channel = juce::jlimit (0, 4, (int) num (x, "channel", 0)); n.move = juce::jlimit (-24.0, 24.0, num (x, "move", 0)); n.threshold = juce::jlimit (-90.0, 0.0, num (x, "threshold", -30)); e.bands.push_back (n); }
        }
        if (juce::MemoryOutputStream m; v["noise"].isString() && juce::Base64::convertFromBase64 (m, v["noise"].toString()))
        { auto* f = static_cast<const float*> (m.getData()); e.noise = std::make_shared<const std::vector<float>> (f, f + m.getDataSize() / sizeof (float)); }
        e.pluginName = v["pluginName"].toString(); e.plugin = v["plugin"].toString(); e.state = v["state"].toString(); e.sidechain = v["sidechain"].toString(); if (v["impulse"].isObject()) { e.impulse = source (v["impulse"]); e.impulsePath = v["impulsePath"].toString(); }
        return e;
    }
    return {};
}

var toVar (const std::vector<SpectralEdit>& v) { return list (v, [] (auto& e) -> var { return Obj() ("id", e.id) ("start", e.start) ("end", e.end) ("low", e.low) ("high", e.high) ("gainDb", e.gainDb) ("fft", e.fftSize) ("heal", e.heal) ("path", list (e.path, [] (auto& d) -> var { return juce::Array<var> { d.frame, d.hz, d.reach, d.octaves, d.begins }; })); }); }
std::vector<SpectralEdit> editsFrom (const var& v) { std::vector<SpectralEdit> r; if (auto* a = v.getArray()) for (auto& e : *a) { r.push_back ({ e["id"].toString(), frames (e, "start"), frames (e, "end"), num (e, "low", 0), num (e, "high", 0), num (e, "gainDb", 0), (int) num (e, "fft", 2048), {}, (bool) e["heal"] }); if (auto* p = e["path"].getArray()) for (auto& d : *p) if (d.size() == 5 && (double) d[1] > 0) r.back().path.push_back ({ (int64) d[0], (double) d[1], (double) d[2], (double) d[3], (bool) d[4] }); } return r; }

var toVar (const Clip& c)
{
    Obj o; o ("id", c.id) ("name", c.name) ("mediaId", c.mediaId) ("start", c.start) ("offset", c.offset) ("length", c.length) ("fadeIn", c.fadeIn) ("fadeOut", c.fadeOut) ("gainDb", c.gainDb)
        ("curve", (int) c.curve) ("reversed", c.reversed) ("speed", c.speed) ("semitones", c.semitones) ("keepPitch", c.keepPitch) ("source", toVar (c.source)) ("dry", toVar (c.dry))
        ("edits", toVar (c.edits));
    if (! c.effects.empty()) o ("effects", toVar (c.effects));
    if (! c.level.empty()) o ("level", list (c.level, [] (auto& q) -> var { return juce::Array<var> { q.frame, q.value }; }));
    if (c.midi) o ("midi", true) ("notes", list (c.notes, [] (auto& n) -> var { return juce::Array<var> { n.start, n.length, n.pitch, n.velocity }; })) ("controls", list (c.controls, [] (auto& k) -> var { return juce::Array<var> { k.frame, (int) k.status, (int) k.a, (int) k.b }; }));
    if (c.group.isNotEmpty()) o ("group", c.group);
    if (c.locked) o ("locked", true);
    if (! c.takes.empty()) o ("takes", list (c.takes, [] (auto& t) -> var { return Obj() ("mediaId", t.mediaId) ("name", t.name) ("shift", t.shift) ("edits", toVar (t.edits)); })) ("take", c.take);
    return o;
}

Clip clip (const var& v)
{
    Clip c; c.id = v["id"].toString(); c.name = v["name"].toString(); c.mediaId = v["mediaId"].toString(); c.start = frames (v, "start"); c.offset = (int64) v["offset"]; c.length = frames (v, "length");
    c.fadeIn = std::min (c.length, frames (v, "fadeIn")); c.fadeOut = std::min (c.length - c.fadeIn, frames (v, "fadeOut")); c.gainDb = num (v, "gainDb", 0); c.curve = pick (v["curve"], FadeCurve::smooth, FadeCurve::equalPower); c.reversed = flag (v, "reversed");
    c.speed = juce::jlimit (0.25, 4.0, num (v, "speed", 1)); c.semitones = juce::jlimit (-24.0, 24.0, num (v, "semitones", 0)); c.keepPitch = flag (v, "keepPitch", true); c.source = source (v["source"]); c.dry = source (v["dry"]);
    c.effects = effectsFrom (v["effects"]); if (auto* a = v["level"].getArray()) { for (auto& q : *a) if (q.size() == 2) c.level.push_back ({ (int64) q[0], juce::jlimit (-60.0, 24.0, (double) q[1]) }); std::stable_sort (c.level.begin(), c.level.end(), [] (auto& a, auto& b) { return a.frame < b.frame; }); }
    if (flag (v, "midi"))
    {
        c.midi = true; c.fadeIn = c.fadeOut = 0;
        if (auto* a = v["notes"].getArray()) for (auto& n : *a) if (n.size() == 4) c.notes.push_back ({ (int64) n[0], std::max<int64> (1, (int64) n[1]), juce::jlimit (0, 127, (int) n[2]), juce::jlimit (1, 127, (int) n[3]) });
        if (auto* a = v["controls"].getArray()) for (auto& k : *a) if (k.size() == 4) c.controls.push_back ({ (int64) k[0], (juce::uint8) (int) k[1], (juce::uint8) ((int) k[2] & 127), (juce::uint8) ((int) k[3] & 127) });
    }
    c.group = v["group"].toString(); c.locked = (bool) v["locked"]; c.edits = editsFrom (v["edits"]); if (auto* a = v["takes"].getArray(); a && a->size() > 1) { for (auto& t : *a) c.takes.push_back ({ t["mediaId"].toString(), t["name"].toString(), (int64) t["shift"], editsFrom (t["edits"]) }); c.take = juce::jlimit (0, (int) c.takes.size() - 1, (int) num (v, "take", 0)); }
    return c;
}

var points (const std::vector<AutoPoint>& p) { return list (p, [] (auto& a) -> var { return Obj() ("frame", a.frame) ("value", a.value); }); }
std::vector<AutoPoint> points (const var& v)
{
    std::vector<AutoPoint> p; if (auto* a = v.getArray()) for (auto& x : *a) p.push_back ({ frames (x, "frame"), num (x, "value", 0) });
    std::stable_sort (p.begin(), p.end(), [] (auto& a, auto& b) { return a.frame < b.frame; }); return p;
}

var toVar (const Track& t)
{
    return Obj() ("id", t.id) ("name", t.name) ("kind", (int) t.kind) ("colour", (int64) t.colour) ("height", t.height) ("inputGainDb", t.inputGainDb) ("volumeDb", t.volumeDb) ("pan", t.pan) ("mute", t.mute) ("solo", t.solo) ("group", t.group)
        ("input", t.input) ("stereoInput", t.stereoInput) ("output", t.output) ("sends", list (t.sends, [] (auto& s) -> var { return Obj() ("bus", s.bus) ("db", s.db) ("pre", s.preFader); }))
        ("effects", toVar (t.effects)) ("clips", list (t.clips, [] (auto& c) { return toVar (c); })) ("volume", points (t.volume)) ("panning", points (t.panning)) ("lanes", list (t.lanes, [] (auto& l) -> var { return Obj() ("target", l.target) ("points", points (l.points)); }));
}

Track track (const var& v)
{
    Track t; t.id = v["id"].toString(); if (t.id.isEmpty()) t.id = newId(); t.name = v["name"].toString(); t.kind = pick (v["kind"], Track::Kind::instrument); t.colour = (juce::uint32) (int64) v["colour"] | 0xff000000; t.height = juce::jlimit (30, 600, (int) num (v, "height", 92));
    t.inputGainDb = num (v, "inputGainDb", 0); t.volumeDb = juce::jlimit (-120.0, 24.0, num (v, "volumeDb", 0)); t.pan = juce::jlimit (-1.0, 1.0, num (v, "pan", 0)); t.mute = flag (v, "mute"); t.solo = flag (v, "solo"); t.group = juce::jlimit (0, 8, (int) num (v, "group", 0)); t.input = (int) num (v, "input", 0); t.stereoInput = flag (v, "stereoInput"); t.output = v["output"].toString();
    if (auto* a = v["sends"].getArray()) for (auto& s : *a) t.sends.push_back ({ s["bus"].toString(), num (s, "db", 0), flag (s, "pre") });
    t.effects = effectsFrom (v["effects"]); if (auto* a = v["clips"].getArray()) for (auto& c : *a) t.clips.push_back (clip (c));
    t.volume = points (v["volume"]); t.panning = points (v["panning"]); if (auto* a = v["lanes"].getArray()) for (auto& l : *a) t.lanes.push_back ({ l["target"].toString(), points (l["points"]) }); return t;
}

var toVar (const Media& m)
{
    Obj i; i ("codec", m.info.codec) ("container", m.info.container) ("sampleRate", m.info.sampleRate) ("channels", m.info.channels) ("bitDepth", m.info.bitDepth) ("bitRate", m.info.bitRate) ("duration", m.info.duration);
    return Obj() ("id", m.id) ("name", m.name) ("originalPath", m.originalPath) ("hash", m.hash) ("kind", (int) m.kind) ("source", toVar (m.source)) ("info", (var) i) ("parentId", m.parentId) ("stem", m.stem) ("model", m.model);
}
Media media (const var& v)
{
    Media m; m.id = v["id"].toString(); m.name = v["name"].toString(); m.originalPath = v["originalPath"].toString(); m.hash = v["hash"].toString(); m.kind = pick (v["kind"], Media::Kind::recording); m.source = source (v["source"]); auto& i = v["info"];
    m.info = { i["codec"].toString(), i["container"].toString(), (int) i["sampleRate"], (int) i["channels"], (int) i["bitDepth"], (int) i["bitRate"], num (i, "duration", 0) }; m.parentId = v["parentId"].toString(); m.stem = v["stem"].toString(); m.model = v["model"].toString(); return m;
}
} // namespace

var toVar (const std::vector<Effect>& fx) { return list (fx, [] (auto& e) { return toVar (e); }); }
std::vector<Effect> effectsFrom (const var& v) { std::vector<Effect> r; if (auto* a = v.getArray()) for (auto& e : *a) if (auto x = effect (e)) r.push_back (*x); return r; }

var toVar (const ExportSettings& s)
{
    Obj t; for (auto& [k, v] : s.tags) t (k.toRawUTF8(), v);
    return Obj() ("format", s.format) ("sampleRate", s.sampleRate) ("bitDepth", s.bitDepth) ("bitrate", s.bitrate) ("quality", s.quality) ("channels", s.channels) ("vbr", s.vbr) ("dither", s.dither) ("normalise", s.normalise)
        ("lufs", s.lufs) ("ceiling", s.ceiling) ("tail", s.tail) ("videoSize", s.videoSize) ("cover", s.cover) ("tags", (var) t);
}
ExportSettings exportFrom (const var& v)
{
    ExportSettings s; if (! v.isObject()) return s;
    if (v["format"].toString().isNotEmpty()) s.format = v["format"].toString();
    s.sampleRate = (int) num (v, "sampleRate", 48000); s.bitDepth = (int) num (v, "bitDepth", 24); s.bitrate = (int) num (v, "bitrate", 320); s.quality = (int) num (v, "quality", 0); s.channels = (int) num (v, "channels", 2); s.vbr = flag (v, "vbr"); s.dither = flag (v, "dither", true); s.normalise = flag (v, "normalise");
    s.lufs = num (v, "lufs", -14); s.ceiling = num (v, "ceiling", -1); s.tail = num (v, "tail", 2); if (v["videoSize"].toString().isNotEmpty()) s.videoSize = v["videoSize"].toString(); s.cover = v["cover"].toString();
    if (auto* t = v["tags"].getDynamicObject()) for (auto& p : t->getProperties()) s.tags[p.name.toString()] = p.value.toString();
    return s;
}

var toVar (const Project& p)
{
    return Obj() ("app", "Yosegi") ("version", 1) ("id", p.id) ("name", p.name) ("sampleRate", p.sampleRate) ("media", list (p.media, [] (auto& m) { return toVar (m.second); })) ("tracks", list (p.tracks, [] (auto& t) { return toVar (*t); })) ("master", toVar (*p.master))
        ("markers", list (p.markers, [] (auto& m) -> var { return Obj() ("id", m.id) ("label", m.label) ("frame", m.frame) ("kind", (int) m.kind); })) ("loopStart", p.loopStart) ("loopEnd", p.loopEnd) ("loop", p.loop) ("bpm", p.bpm) ("beatOffset", p.beatOffset) ("beatsPerBar", p.beatsPerBar) ("tempos", list (p.tempos, [] (auto& t) -> var { return Obj() ("frame", t.frame) ("bpm", t.bpm) ("beatsPerBar", t.beatsPerBar); })) ("crossfade", p.crossfade) ("softCuts", p.softCuts) ("reference", p.reference) ("referenceLufs", p.referenceLufs) ("export", toVar (p.exporting));
}

Project projectFrom (const var& v)
{
    if (v["app"].toString() != "Yosegi") throw std::runtime_error ("This is not a Yosegi project");
    if ((int) v["version"] > 1) throw std::runtime_error ("This project was made with a newer version of Yosegi");
    Project p; p.id = v["id"].toString(); p.name = v["name"].toString(); p.sampleRate = juce::jlimit (8000, 384000, (int) num (v, "sampleRate", 48000));
    if (auto* a = v["media"].getArray()) for (auto& m : *a) { auto x = media (m); p.media[x.id] = x; }
    if (auto* a = v["tracks"].getArray()) for (auto& t : *a) p.add (track (t));
    { auto m = track (v["master"]); m.id = "master"; m.name = "Master"; m.kind = Track::Kind::master; p.master = std::make_shared<const Track> (std::move (m)); }
    // Routing must stay a tree toward the master, whatever the file says.
    for (auto id : [&] { std::vector<String> ids; for (auto& t : p.tracks) ids.push_back (t->id); return ids; }())
    {
        auto* t = p.edit (id); auto bus = [&p] (const String& b) { auto* x = p.track (b); return x != nullptr && x->kind == Track::Kind::bus; };
        if (t->output.isNotEmpty() && (! bus (t->output) || p.wouldLoop (id, t->output))) t->output.clear();
        std::erase_if (t->sends, [&] (auto& s) { return ! bus (s.bus) || p.wouldLoop (id, s.bus); }); tidyLanes (p, *t);
    }
    if (auto* a = v["markers"].getArray()) for (auto& m : *a) p.markers.push_back ({ m["id"].toString(), m["label"].toString(), frames (m, "frame"), pick (m["kind"], Marker::Kind::sync) });
    p.loopStart = frames (v, "loopStart"); p.loopEnd = frames (v, "loopEnd"); p.loop = flag (v, "loop") && p.loopEnd > p.loopStart; p.bpm = juce::jlimit (0.0, 999.0, num (v, "bpm", 0)); p.beatOffset = (int64) v["beatOffset"]; p.beatsPerBar = juce::jlimit (1, 32, (int) num (v, "beatsPerBar", 4)); if (auto* a = v["tempos"].getArray()) for (auto& t : *a) p.tempos.push_back ({ frames (t, "frame"), juce::jlimit (1.0, 999.0, num (t, "bpm", 120)), juce::jlimit (1, 32, (int) num (t, "beatsPerBar", 4)) }); p.crossfade = flag (v, "crossfade"); p.softCuts = flag (v, "softCuts"); p.reference = v["reference"].toString(); p.referenceLufs = num (v, "referenceLufs", -200); if (! p.media.contains (p.reference)) p.reference.clear(); p.exporting = exportFrom (v["export"]); // projects from before crossfades keep their sound
    return p;
}
} // namespace yosegi
