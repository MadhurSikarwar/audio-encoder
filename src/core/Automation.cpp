#include "Automation.h"
#include "Dsp.h"

namespace yosegi
{
double LaneInfo::at (double p) const
{
    p = juce::jlimit (0.0, 1.0, p); const double v = log ? lo * std::pow (hi / lo, p) : lo + p * (hi - lo);
    return stepped ? std::round (v) : juce::jlimit (lo, hi, std::round (v / step) * step);
}
String LaneInfo::text (double v) const
{
    if (! options.empty()) return options[(size_t) juce::jlimit (0, (int) options.size() - 1, juce::roundToInt (v))];
    const int digits = step >= 1 ? 0 : step >= 0.1 ? 1 : 2; auto s = digits ? String (v, digits) : String (juce::roundToInt (v)); return unit.isEmpty() ? s : s + " " + unit;
}

std::pair<String, String> effectLane (const String& lane)
{
    if (! lane.startsWith ("fx:")) return {};
    const auto rest = lane.substring (3); return { rest.upToFirstOccurrenceOf (":", false, false), rest.fromFirstOccurrenceOf (":", false, false) };
}

std::optional<LaneInfo> laneInfo (const Project& p, const Track& t, const String& lane)
{
    static const std::vector<const char*> offOn { "Off", "On" };
    if (lane == "volume") return LaneInfo { "Volume", "dB", -48, 12, 0, 0.1 };
    if (lane == "pan") return LaneInfo { "Pan", {}, -1, 1, 0, 0.01 };
    if (lane == "mute") return LaneInfo { "Mute", {}, 0, 1, t.mute ? 1.0 : 0.0, 1, false, true, offOn };
    if (lane.startsWith ("send:"))
    {
        const auto id = lane.substring (5); const auto* b = p.track (id); if (b == nullptr) return {};
        for (auto& s : t.sends) if (s.bus == id) return LaneInfo { "Send to " + b->name, "dB", -60, 12, s.db, 0.1 };
        return {};
    }
    const auto [id, what] = effectLane (lane); const Effect* e = nullptr; int same = 0, which = 0;
    for (auto& x : t.effects) { if (x.id == id) e = &x; } if (e == nullptr) return {};
    for (auto& x : t.effects) if (x.type == e->type && x.pluginName == e->pluginName) { ++same; if (x.id == id) which = same; }
    const auto name = (e->type == FxType::plugin ? e->pluginName : String (spec (e->type).label)) + (same > 1 ? " " + String (which) : String()) + ": ";
    if (what == "on") return LaneInfo { name + "on", {}, 0, 1, e->bypass ? 0.0 : 1.0, 1, false, true, offOn };
    if (e->type == FxType::plugin) return what.startsWithChar ('p') ? std::optional (LaneInfo { name + "parameter " + String (what.substring (1).getIntValue() + 1), {}, 0, 1, 0, 0.001 }) : std::nullopt;
    if (what.startsWith ("band"))
    {
        const int i = what.substring (4).getIntValue(); if (i < 0 || i >= (int) e->bands.size()) return {}; const auto& b = e->bands[(size_t) i]; const auto n = name + "band " + String (i + 1) + " ";
        if (what.endsWith (".freq")) return LaneInfo { n + "frequency", "Hz", 20, 20000, b.freq, 1, true };
        if (what.endsWith (".gain") && hasGain (b.type)) return LaneInfo { n + "gain", "dB", -24, 24, b.gain, 0.1 };
        if (what.endsWith (".q")) return LaneInfo { n + "Q", {}, 0.1, 40, b.q, 0.01, true };
        return {};
    }
    const auto& ps = spec (e->type).params; for (size_t i = 0; i < ps.size(); ++i) if (what == ps[i].key) return LaneInfo { name + String (ps[i].label).toLowerCase(), ps[i].unit, ps[i].min, ps[i].max, e->params[i], ps[i].step, ps[i].log, ! ps[i].options.empty(), ps[i].options };
    return {};
}

std::vector<String> possibleLanes (const Project& p, const Track& t)
{
    std::vector<String> v { "volume", "pan" }; if (t.kind != Track::Kind::master) v.push_back ("mute"); for (auto& s : t.sends) if (p.track (s.bus)) v.push_back ("send:" + s.bus);
    for (auto& e : t.effects)
    {
        const auto fx = "fx:" + e.id + ":"; v.push_back (fx + "on"); for (auto& q : spec (e.type).params) v.push_back (fx + q.key);
        for (int i = 0; i < (int) e.bands.size(); ++i) for (auto* w : { "freq", "gain", "q" }) if (std::strcmp (w, "gain") != 0 || hasGain (e.bands[(size_t) i].type)) v.push_back (fx + "band" + String (i) + "." + w);
    }
    return v;
}

const std::vector<AutoPoint>& lanePoints (const Track& t, const String& lane)
{
    static const std::vector<AutoPoint> none; if (lane == "volume") return t.volume; if (lane == "pan") return t.panning;
    for (auto& l : t.lanes) if (l.target == lane) return l.points; return none;
}
std::vector<AutoPoint>& lanePoints (Track& t, const String& lane)
{
    if (lane == "volume") return t.volume; if (lane == "pan") return t.panning;
    for (auto& l : t.lanes) if (l.target == lane) return l.points; t.lanes.push_back ({ lane, {} }); return t.lanes.back().points;
}

double curveAt (const std::vector<AutoPoint>& p, int64 f, bool stepped, bool log)
{
    if (p.empty()) return 0; if (f <= p.front().frame) return p.front().value; if (f >= p.back().frame) return p.back().value;
    const auto b = std::upper_bound (p.begin(), p.end(), f, [] (int64 x, auto& q) { return x < q.frame; }), a = b - 1; if (stepped) return a->value;
    const double k = (double) (f - a->frame) / (double) (b->frame - a->frame); return log && a->value > 0 && b->value > 0 ? a->value * std::pow (b->value / a->value, k) : a->value + (b->value - a->value) * k;
}

double lineGain (const Clip& c, int64 f) { if (c.level.empty()) return 1; const double v = curveAt (c.level, c.offset + f); return v <= -59.95 ? 0 : dbToGain (v); }

void tidyLanes (const Project& p, Track& t) { std::erase_if (t.lanes, [&] (auto& l) { return l.points.empty() || ! laneInfo (p, t, l.target); }); }
} // namespace yosegi
