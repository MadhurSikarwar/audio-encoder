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
        const auto* t = p.track (id); if (t->volume.empty() && t->panning.empty() && t->lanes.empty()) continue;
        auto* e = p.edit (id); std::vector<std::vector<AutoPoint>*> all { &e->volume, &e->panning }; for (auto& l : e->lanes) all.push_back (&l.points);
        for (auto* v : all) { std::erase_if (*v, [&] (auto& q) { return drop (q.frame); }); for (auto& q : *v) q.frame = to (q.frame); }
    }
    std::erase_if (p.markers, [&] (auto& m) { return drop (m.frame); }); for (auto& m : p.markers) m.frame = to (m.frame);
    // Bars after a cut keep their tempo, so the last change inside it moves to the join.
    { std::vector<TempoChange> keep; std::optional<TempoChange> last; for (auto& c : p.tempos) if (drop (c.frame)) last = c; else keep.push_back (c); for (auto& c : keep) c.frame = to (c.frame); if (last) { last->frame = to (last->frame); if (! std::any_of (keep.begin(), keep.end(), [&] (auto& c) { return c.frame == last->frame; })) keep.push_back (*last); } std::sort (keep.begin(), keep.end(), [] (auto& a, auto& b) { return a.frame < b.frame; }); p.tempos = keep; }
    if (p.bpm > 0) p.beatOffset = p.beatOffset < 0 ? p.beatOffset : to (p.beatOffset);
    p.loopStart = to (p.loopStart); p.loopEnd = to (p.loopEnd); if (p.loopEnd <= p.loopStart) { p.loop = false; p.loopStart = p.loopEnd = 0; }
}
} // namespace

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
    // Pieces put together from different takes meet end to end. A very short crossfade keeps the joins from clicking.
    constexpr int64 join = 240;
    for (size_t i = 0; i + 1 < order.size(); ++i)
    {
        auto &a = v[order[i]], &b = v[order[i + 1]];
        if (a.end() != b.start || a.takes.empty() || b.takes.empty() || a.length <= join || b.length <= join || (a.source == b.source && a.offset + a.length == b.offset)) continue;
        a.length += join; a.fadeOut = std::max (a.fadeOut, join); b.fadeIn = std::max (b.fadeIn, join);
    }
    return v;
}

Clip withTake (const Clip& was, int index, const Source& wet, const Source& dry)
{
    Clip c = was; if (index < 0 || index >= (int) c.takes.size()) return c;
    c.takes[(size_t) c.take].edits = c.edits; const auto& to = c.takes[(size_t) index]; const auto by = (int64) std::llround ((double) (to.shift - c.takes[(size_t) c.take].shift) / c.speed);
    const int64 plain = (c.reversed ? c.source.frames - c.offset - c.length : c.offset) + by; // position as if nothing were reversed
    c.offset = c.reversed ? wet.frames - plain - c.length : plain; c.mediaId = to.mediaId; c.edits = to.edits; c.take = index; c.source = wet; c.dry = dry; return c;
}

String placeRecording (Project& p, const Recorded& r)
{
    p.media[r.media.id] = r.media; auto* t = p.edit (r.trackId); if (t == nullptr) return {};
    const int64 total = r.media.source.frames; Clip c; c.id = newId(); c.name = r.media.name; c.mediaId = r.media.id; c.source = c.dry = r.media.source; c.start = r.start; c.length = total;
    if (const int64 len = r.loopEnd - r.loopStart; len > 0)
    {
        // The file runs on while the loop goes round, so every pass is a stretch of the same file.
        const int64 first = r.loopStart - r.start, least = std::min<int64> (len / 4, r.sampleRate); std::vector<Take> takes; int best = 0;
        for (int64 at = first; total - at >= least || takes.empty(); at += len) { takes.push_back ({ r.media.id, "Take " + String ((int) takes.size() + 1), at, {} }); if (total - at >= len * 9 / 10) best = (int) takes.size() - 1; if (takes.size() == 200) break; }
        c.start = r.loopStart; c.offset = takes[(size_t) best].shift; c.length = takes.size() > 1 ? len : std::min (len, total - first); if (takes.size() > 1) { c.takes = std::move (takes); c.take = best; }
    }
    else if (r.punchOut > r.punchIn)
    {
        // Everything was recorded, but only the punched stretch is shown. Its edges can be dragged out later. A few milliseconds overlap the old audio.
        const int64 lap = r.sampleRate / 100, a = std::max ({ r.start, r.punchIn - lap, (int64) 0 }), b = std::min (r.start + total, r.punchOut + lap); if (b <= a) return {}; c.start = a; c.offset = a - r.start; c.length = b - a;
    }
    if (c.start < 0) { c.offset -= c.start; c.length += c.start; c.start = 0; } if (c.length <= 0) return {};

    const int64 lap = r.punchOut > r.punchIn ? r.sampleRate / 50 : 0, a = c.start + lap / 2, b = c.end() - lap / 2; splitAll (*t, a); splitAll (*t, b); std::vector<Clip> under; for (auto& x : t->clips) if (x.start >= a && x.end() <= b) under.push_back (x);
    std::erase_if (t->clips, [&] (auto& x) { return x.start >= a && x.end() <= b; });
    // Neighbours reach into the overlap again, so that the old and the new audio fade into each other.
    if (lap > 0) for (auto& x : t->clips) { if (x.end() == a) x.length += lap / 2; else if (x.start == b && x.offset >= lap / 2) { x.start -= lap / 2; x.offset -= lap / 2; x.length += lap / 2; } }
    if (under.size() == 1 && under[0].length >= (b - a) * 9 / 10 && under[0].speed == 1 && under[0].semitones == 0 && ! under[0].reversed)
    {
        const auto& old = under[0]; std::vector<Take> before = old.takes; if (before.empty()) before.push_back ({ old.mediaId, old.name, 0, old.edits }); else before[(size_t) old.take].edits = old.edits;
        // Both clips describe the frame at c.start: that fixes how the older takes line up with the new one.
        const int64 oldShift = old.takes.empty() ? 0 : old.takes[(size_t) old.take].shift, newShift = c.takes.empty() ? 0 : c.takes[(size_t) c.take].shift, move = (c.offset - newShift) - (old.offset + c.start - old.start - oldShift); for (auto& x : before) x.shift -= move;
        if (c.takes.empty()) c.takes.push_back ({ c.mediaId, c.name, 0, {} }); const int n = (int) before.size(); c.takes.insert (c.takes.begin(), before.begin(), before.end()); c.take += n; for (size_t i = 0; i < c.takes.size(); ++i) if (c.takes[i].name.startsWith ("Take ") || (int) i >= n) c.takes[i].name = "Take " + String ((int) i + 1);
    }
    t->clips.push_back (c); return c.id;
}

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
