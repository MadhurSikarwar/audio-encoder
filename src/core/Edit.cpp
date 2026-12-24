#include "Edit.h"
#include <numeric>

namespace yosegi
{
std::optional<Clip> splitClip (Clip& c, int64 at)
{
    const int64 d = at - c.start; if (d <= 0 || d >= c.length) return {};
    Clip r = c; r.id = newId(); r.start += d; r.offset += d; r.length -= d; r.fadeIn = 0; r.fadeOut = std::min (r.fadeOut, r.length);
    c.length = d; c.fadeOut = 0; c.fadeIn = std::min (c.fadeIn, d); return r;
}

std::vector<Clip> playedClips (const Track& t, bool crossfade)
{
    auto v = t.clips; if (! crossfade || v.size() < 2) return v;
    std::vector<size_t> order (v.size()); std::iota (order.begin(), order.end(), size_t (0)); std::stable_sort (order.begin(), order.end(), [&] (size_t a, size_t b) { return v[a].start < v[b].start; });
    for (size_t i = 0; i < order.size(); ++i)
        for (size_t j = i + 1; j < order.size(); ++j)
        {
            auto &a = v[order[i]], &b = v[order[j]]; if (b.start >= a.end()) break;
            if (b.start == a.start || b.end() <= a.end()) continue;
            const int64 n = a.end() - b.start; a.fadeOut = std::max (a.fadeOut, n); b.fadeIn = std::max (b.fadeIn, n);
        }
    return v;
}

namespace
{
using Span = std::pair<int64, int64>;
std::vector<Span> joined (std::vector<Span> v)
{
    std::sort (v.begin(), v.end()); std::vector<Span> r;
    for (auto& s : v) if (! r.empty() && s.first <= r.back().second) r.back().second = std::max (r.back().second, s.second); else r.push_back (s);
    return r;
}
/** The parts of a that b does not cover. Both must be sorted and joined. */
std::vector<Span> without (const std::vector<Span>& a, const std::vector<Span>& b)
{
    std::vector<Span> r;
    for (auto [from, to] : a) { for (auto& s : b) { if (s.second <= from || s.first >= to) continue; if (s.first > from) r.push_back ({ from, s.first }); from = std::max (from, s.second); } if (from < to) r.push_back ({ from, to }); }
    return r;
}
std::vector<String> trackIds (const Project& p) { std::vector<String> v; for (auto& t : p.tracks) v.push_back (t->id); return v; }
void splitAll (Track& t, int64 at) { std::vector<Clip> more; for (auto& c : t.clips) if (auto r = splitClip (c, at)) more.push_back (*r); t.clips.insert (t.clips.end(), more.begin(), more.end()); }

/** Moves everything that is not a clip: automation, markers and the loop. `drop` says which positions disappear. */
void remap (Project& p, const std::function<int64 (int64)>& to, const std::function<bool (int64)>& drop)
{
    auto ids = trackIds (p); ids.push_back ("master");
    for (auto& id : ids)
    {
        const auto* t = p.track (id); if (t->volume.empty() && t->panning.empty()) continue;
        auto* e = p.edit (id); for (auto* v : { &e->volume, &e->panning }) { std::erase_if (*v, [&] (auto& q) { return drop (q.frame); }); for (auto& q : *v) q.frame = to (q.frame); }
    }
    std::erase_if (p.markers, [&] (auto& m) { return drop (m.frame); }); for (auto& m : p.markers) m.frame = to (m.frame);
    p.loopStart = to (p.loopStart); p.loopEnd = to (p.loopEnd); if (p.loopEnd <= p.loopStart) { p.loop = false; p.loopStart = p.loopEnd = 0; }
}
} // namespace

void removeAndClose (Project& p, const std::vector<String>& ids)
{
    auto gone = [&] (const Clip& c) { return std::find (ids.begin(), ids.end(), c.id) != ids.end(); };
    for (auto& id : trackIds (p))
    {
        if (! std::any_of (p.track (id)->clips.begin(), p.track (id)->clips.end(), gone)) continue;
        auto* t = p.edit (id); std::vector<Span> cut, keep; for (auto& c : t->clips) (gone (c) ? cut : keep).push_back ({ c.start, c.end() });
        const auto gaps = without (joined (cut), joined (keep)); std::erase_if (t->clips, gone);
        for (auto& c : t->clips) { int64 by = 0; for (auto& g : gaps) if (g.second <= c.start) by += g.second - g.first; c.start -= by; }
    }
}

void cutTime (Project& p, int64 a, int64 b)
{
    a = std::max<int64> (0, a); if (b <= a) return; const int64 n = b - a;
    for (auto& id : trackIds (p))
    {
        if (p.track (id)->clips.empty()) continue;
        auto* t = p.edit (id); splitAll (*t, a); splitAll (*t, b); std::erase_if (t->clips, [&] (auto& c) { return c.start >= a && c.end() <= b; }); for (auto& c : t->clips) if (c.start >= b) c.start -= n;
    }
    remap (p, [=] (int64 f) { return f <= a ? f : f >= b ? f - n : a; }, [=] (int64 f) { return f >= a && f < b; });
}

void insertTime (Project& p, int64 at, int64 n)
{
    at = std::max<int64> (0, at); if (n <= 0) return;
    for (auto& id : trackIds (p)) { if (p.track (id)->clips.empty()) continue; auto* t = p.edit (id); splitAll (*t, at); for (auto& c : t->clips) if (c.start >= at) c.start += n; }
    remap (p, [=] (int64 f) { return f >= at ? f + n : f; }, [] (int64) { return false; });
}
} // namespace yosegi
