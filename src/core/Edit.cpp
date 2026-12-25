#include "Edit.h"
#include "Automation.h"
#include "Dsp.h"
#include "Engine.h"
#include <numeric>

namespace yosegi
{
Clip twinOf (const Clip& c) { Clip n = c; n.id = newId(); n.effects = cloneEffects (n.effects); return n; }

std::optional<Clip> splitClip (Clip& c, int64 at)
{
    const int64 d = at - c.start; if (d <= 0 || d >= c.length) return {};
    // Clips of one group that are cut at the same place make one group of what lies before it, and one of what lies after.
    Clip r = twinOf (c); if (c.group.isNotEmpty()) r.group = String::toHexString ((c.group + ":" + String (at)).hashCode64()); r.start += d; r.offset += d; r.length -= d; r.fadeIn = 0; r.fadeOut = std::min (r.fadeOut, r.length);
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

double lipIn (const Lips& l, int64 i) { return i < l.in ? 0.5 - 0.5 * std::cos (pi * (double) (i + l.before + 1) / (l.before + l.in + 1)) : 1; }
double lipOut (const Lips& l, int64 length, int64 i) { return i >= length - l.out ? 0.5 + 0.5 * std::cos (pi * (double) (i - length + l.out + 1) / (l.out + l.after + 1)) : 1; }

std::vector<Lips> cutLips (const std::vector<Clip>& v, int length)
{
    std::vector<Lips> r (v.size()); auto carriesOn = [] (const Clip& a, const Clip& b) { return a.end() == b.start && a.source == b.source && a.offset + a.length == b.offset && a.gainDb == b.gainDb; };
    std::vector<size_t> order; for (size_t i = 0; i < v.size(); ++i) if (! v[i].midi) order.push_back (i); std::stable_sort (order.begin(), order.end(), [&] (size_t a, size_t b) { return v[a].start < v[b].start; });
    // For each clip the one that begins where it ends, or less than `length` later. One that carries on with the same sound comes first.
    std::vector<size_t> next (v.size(), v.size()); std::vector<bool> into (v.size()), from (v.size());
    for (auto i : order)
    {
        const auto end = v[i].end(); for (auto it = std::lower_bound (order.begin(), order.end(), end, [&] (size_t k, int64 f) { return v[k].start < f; }); it != order.end() && v[*it].start < end + length; ++it)
        {
            if (*it == i) continue; if (carriesOn (v[i], v[*it])) { into[i] = from[*it] = true; next[i] = v.size(); break; } if (next[i] == v.size()) next[i] = *it;
        }
    }
    for (auto i : order)
    {
        const auto& c = v[i]; if (! from[i] && c.fadeIn < length && c.offset > 0) r[i].before = (int) std::min<int64> ({ length, c.offset, c.start }); if (! into[i] && c.fadeOut < length) r[i].after = (int) std::clamp<int64> (c.source.frames - c.offset - c.length, 0, length);
    }
    for (auto i : order)
    {
        if (next[i] == v.size() || from[next[i]]) continue; const auto &a = v[i], &b = v[next[i]]; auto &x = r[i], &y = r[next[i]]; const int gap = (int) (b.start - a.end());
        y.before = (int) std::min<int64> (y.before, a.length / 2 + gap);
        if (y.before >= gap) { y.in = gap > 0 ? 0 : (int) std::min<int64> ({ x.after, length - y.before, b.length / 2 }); x.out = y.before - gap; x.after = std::min (x.after, gap + y.in); }
        else if (x.after > 0) { x.after = std::min (x.after, gap - y.before); x.out = (int) std::min<int64> (length - x.after, a.length / 2); } // too little lies before the second clip, so the first is gone by then
    }
    return r;
}

int64 zeroNear (const Clip& c, int64 at, int reach)
{
    if (c.midi || at <= c.start || at >= c.end()) return at; const auto f = PcmFile::open (c.source); if (! f) return at; const int n = reach * 2 + 2; std::vector<float> l ((size_t) n), r ((size_t) n); f->read (c.offset + at - c.start - reach - 1, n, l.data(), r.data());
    // Both channels count: the best place is where the wave turns from below to above, or is quietest.
    int64 best = at; double least = 1e9; for (int i = 1; i < n; ++i) { const double a = (l[(size_t) i - 1] + r[(size_t) i - 1]) * 0.5, b = (l[(size_t) i] + r[(size_t) i]) * 0.5; if (! (a <= 0 && b > 0)) continue; const int far_ = std::abs (i - reach - 1); if (far_ < least) { least = far_; best = at + i - reach - 1; } } return juce::jlimit (c.start, c.end(), best);
}

Clip withTake (const Clip& was, int index, const Source& wet, const Source& dry)
{
    Clip c = was; if (index < 0 || index >= (int) c.takes.size()) return c;
    c.takes[(size_t) c.take].edits = c.edits; const auto& to = c.takes[(size_t) index]; const auto by = (int64) std::llround ((double) (to.shift - c.takes[(size_t) c.take].shift) / c.speed);
    const int64 plain = (c.reversed ? c.source.frames - c.offset - c.length : c.offset) + by; // position as if nothing were reversed
    c.offset = c.reversed ? wet.frames - plain - c.length : plain; for (auto& q : c.level) q.frame += c.offset - was.offset; c.mediaId = to.mediaId; c.edits = to.edits; c.take = index; c.source = wet; c.dry = dry; return c;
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

void removeClips (Project& p, const std::vector<String>& ids)
{
    const std::set<String> gone (ids.begin(), ids.end()); auto in = [&] (const Clip& c) { return gone.contains (c.id); }; for (auto& id : trackIds (p)) if (const auto& c = p.track (id)->clips; std::any_of (c.begin(), c.end(), in)) std::erase_if (p.edit (id)->clips, in);
}

bool Selection::covers (const String& track, const Clip& c) const { return c.start < end && c.end() > start && (clips.empty() ? tracks.contains (track) : clips.contains (c.id)); }
bool touches (const Project& p, const Selection& s) { for (auto& t : p.tracks) for (auto& c : t->clips) if (s.covers (t->id, c)) return true; return false; }

std::vector<String> isolate (Project& p, const Selection& s)
{
    std::vector<std::pair<int64, String>> found;
    for (auto& id : trackIds (p))
    {
        if (! std::any_of (p.track (id)->clips.begin(), p.track (id)->clips.end(), [&] (auto& c) { return s.covers (id, c); })) continue;
        auto* t = p.edit (id); std::vector<Clip> more;
        for (auto& c : t->clips) { if (! s.covers (id, c)) continue; auto* inside = &c; if (auto r = splitClip (c, s.start)) { more.push_back (*r); inside = &more.back(); } const auto first = std::pair (inside->start, inside->id); if (auto r = splitClip (*inside, s.end)) more.push_back (*r); found.push_back (first); }
        t->clips.insert (t->clips.end(), more.begin(), more.end());
    }
    std::sort (found.begin(), found.end()); std::vector<String> ids; for (auto& f : found) ids.push_back (f.second); return ids;
}

void clearSelection (Project& p, const Selection& s) { const auto ids = isolate (p, s); removeClips (p, ids); }

void closeSelection (Project& p, const Selection& s)
{
    std::set<String> on; for (auto& t : p.tracks) for (auto& c : t->clips) if (s.covers (t->id, c)) on.insert (t->id); clearSelection (p, s);
    // Everything on these tracks closes up, also where the selection reached beyond the sound.
    for (auto& id : on) for (auto& c : p.edit (id)->clips) if (c.start >= s.end) c.start -= s.end - s.start;
}

void fadeSelection (Project& p, const Selection& s, bool in)
{
    std::vector<String> ids; for (auto& t : p.tracks) for (auto& c : t->clips) if (s.covers (t->id, c)) ids.push_back (c.id);
    for (auto& id : ids)
    {
        auto [t, c] = p.editClip (id); if (! c || c->midi) continue;
        // A fade that begins or ends with its clip is simply that clip's fade.
        if (in && s.start <= c->start) { c->fadeIn = std::min (s.end, c->end()) - c->start; c->fadeOut = std::min (c->fadeOut, c->length - c->fadeIn); continue; }
        if (! in && s.end >= c->end()) { c->fadeOut = c->end() - std::max (s.start, c->start); c->fadeIn = std::min (c->fadeIn, c->length - c->fadeOut); continue; }
        for (auto& piece : isolate (p, { s.start, s.end, {}, { id } })) if (auto [o, x] = p.editClip (piece); x) (in ? x->fadeIn : x->fadeOut) = x->length;
    }
}

void changeVolume (Project& p, const Selection& s, double db, int sr)
{
    std::vector<String> ids; for (auto& t : p.tracks) for (auto& c : t->clips) if (! c.midi && s.covers (t->id, c)) ids.push_back (c.id); const int64 ramp = std::max (2, sr / 200);
    for (auto& id : ids)
    {
        auto [t, c] = p.editClip (id); if (! c) continue; if (s.start <= c->start && s.end >= c->end()) { c->gainDb = juce::jlimit (-60.0, 24.0, c->gainDb + db); continue; }
        const int64 shift = c->offset - c->start, a = std::max (s.start, c->start) + shift, b = std::min (s.end, c->end()) + shift; const bool from = s.start > c->start, to = s.end < c->end(); const auto was = c->level; auto at = [&] (int64 f) { return was.empty() ? 0.0 : curveAt (was, f); }; auto moved = [&] (int64 f) { return juce::jlimit (-60.0, 24.0, at (f) + db); };
        // The ramps lie outside the selection, so that all of it gets the full change.
        std::vector<AutoPoint> next; const int64 lo = from ? std::max<int64> (c->offset, a - ramp) : a, hi = to ? std::min (c->offset + c->length, b + ramp) : b; for (auto& q : was) if (q.frame < lo) next.push_back (q); if (from) next.push_back ({ lo, at (lo) }); next.push_back ({ a, moved (a) }); for (auto& q : was) if (q.frame > a && q.frame < b) next.push_back ({ q.frame, juce::jlimit (-60.0, 24.0, q.value + db) }); next.push_back ({ b, moved (b) }); if (to) next.push_back ({ hi, at (hi) }); for (auto& q : was) if (q.frame > hi) next.push_back (q);
        // Points that lie on the line between their neighbours say nothing.
        for (size_t i = 1; i + 1 < next.size();) { const auto &x = next[i - 1], &y = next[i], &z = next[i + 1]; const double on = x.value + (z.value - x.value) * (double) (y.frame - x.frame) / (double) std::max<int64> (1, z.frame - x.frame); if (std::abs (on - y.value) < 1e-6) next.erase (next.begin() + (std::ptrdiff_t) i); else ++i; } if (std::all_of (next.begin(), next.end(), [] (auto& q) { return std::abs (q.value) < 1e-6; })) next.clear(); c->level = next;
    }
}

std::vector<String> splitAt (Project& p, const String& id, std::vector<int64> at)
{
    auto [t, c] = p.editClip (id); if (! c) return {}; std::sort (at.begin(), at.end(), std::greater<>()); std::vector<Clip> more; std::vector<String> ids { id }; Clip rest = *c; for (auto f : at) if (auto r = splitClip (rest, f)) { ids.insert (ids.begin() + 1, r->id); more.push_back (*r); } *c = rest; t->clips.insert (t->clips.end(), more.begin(), more.end()); return ids;
}
std::vector<String> keepOnly (Project& p, const String& id, const std::vector<std::pair<int64, int64>>& keep)
{
    std::vector<int64> at; for (auto& k : keep) { at.push_back (k.first); at.push_back (k.second); } std::vector<String> left; auto* t = p.edit (p.clip (id).first ? p.clip (id).first->id : String()); if (! t) return left; const auto pieces = splitAt (p, id, at); t = p.edit (p.clip (pieces[0]).first->id); const std::set<String> made (pieces.begin(), pieces.end()); std::set<String> stay;
    std::erase_if (t->clips, [&] (auto& c) { if (! made.contains (c.id)) return false; const auto mid = c.start + c.length / 2; const bool in = std::any_of (keep.begin(), keep.end(), [&] (auto& k) { return mid >= k.first && mid < k.second; }); if (in) stay.insert (c.id); return ! in; }); for (auto& x : pieces) if (stay.contains (x)) left.push_back (x); return left;
}
void closeUp (Project& p, const std::vector<String>& ids)
{
    const std::set<String> chosen (ids.begin(), ids.end());
    for (auto& id : trackIds (p))
    {
        if (std::none_of (p.track (id)->clips.begin(), p.track (id)->clips.end(), [&] (auto& c) { return chosen.contains (c.id); })) continue;
        std::vector<Clip*> v; for (auto& c : p.edit (id)->clips) if (chosen.contains (c.id)) v.push_back (&c); std::stable_sort (v.begin(), v.end(), [] (auto* a, auto* b) { return a->start < b->start; }); for (size_t i = 1; i < v.size(); ++i) v[i]->start = v[i - 1]->end();
    }
}

double peakOf (const Project& p, const Selection& s)
{
    double top = 0; std::vector<float> l (4096), r (4096);
    for (auto& t : p.tracks) for (auto& c : t->clips)
    {
        if (c.midi || ! s.covers (t->id, c)) continue; const auto f = PcmFile::open (c.source); if (! f) continue; const double g = dbToGain (c.gainDb); const bool plain = c.level.empty() && c.fadeIn == 0 && c.fadeOut == 0;
        for (int64 at = std::max (s.start, c.start), end = std::min (s.end, c.end()); at < end; at += 4096) { const int n = (int) std::min<int64> (4096, end - at); f->read (c.offset + at - c.start, n, l.data(), r.data()); for (int i = 0; i < n; ++i) { const double v = std::max (std::abs (l[(size_t) i]), std::abs (r[(size_t) i])); top = std::max (top, plain ? v * g : v * g * fadeGain (c, at - c.start + i) * lineGain (c, at - c.start + i)); } }
    }
    return top;
}

Copied copySelection (const Project& p, const Selection& s)
{
    Project q = p; Copied out; out.length = s.end - s.start; for (auto& id : isolate (q, s)) { const auto [t, c] = q.clip (id); auto n = *c; n.start -= s.start; out.pieces.push_back ({ t->id, n }); } return out;
}
Copied copyClips (const Project& p, const std::vector<String>& ids)
{
    Copied out; int64 a = std::numeric_limits<int64>::max(), b = 0; for (auto& id : ids) if (const auto [t, c] = p.clip (id); c) { out.pieces.push_back ({ t->id, *c }); a = std::min (a, c->start); b = std::max (b, c->end()); } for (auto& q : out.pieces) q.clip.start -= a; out.length = out.empty() ? 0 : b - a; return out;
}

std::vector<String> paste (Project& p, const Copied& what, int64 at, const String& onto, bool makeRoom)
{
    std::vector<String> made; if (what.empty()) return made; at = std::max<int64> (0, at); const bool one = std::all_of (what.pieces.begin(), what.pieces.end(), [&] (auto& q) { return q.track == what.pieces[0].track; });
    auto fits = [&] (const String& id, const Clip& c) { const auto* t = p.track (id); return t != nullptr && t->kind == (c.midi ? Track::Kind::instrument : Track::Kind::audio); }; auto goal = [&] (const Copied::Piece& q) { return one && fits (onto, q.clip) ? onto : fits (q.track, q.clip) ? q.track : String(); };
    std::set<String> on; for (auto& q : what.pieces) if (const auto g = goal (q); g.isNotEmpty()) on.insert (g);
    for (auto& id : on) { if (makeRoom) { auto* t = p.edit (id); splitAll (*t, at); for (auto& c : t->clips) if (c.start >= at) c.start += what.length; } else clearSelection (p, { at, at + what.length, { id }, {} }); }
    for (auto& q : what.pieces) if (const auto g = goal (q); g.isNotEmpty()) { auto n = twinOf (q.clip); n.start += at; made.push_back (n.id); p.edit (g)->clips.push_back (n); }
    std::vector<Clip*> copies; for (auto& id : made) copies.push_back (p.editClip (id).second); freeCopies (copies); return made;
}

void freeCopies (const std::vector<Clip*>& v) { std::map<String, String> own; for (auto* c : v) { c->locked = false; if (c->group.isEmpty()) continue; auto& g = own[c->group]; if (g.isEmpty()) g = newId(); c->group = g; } }
std::vector<String> withMates (const Project& p, const std::vector<String>& ids)
{
    std::set<String> groups, have (ids.begin(), ids.end()); for (auto& id : ids) if (const auto* c = p.clip (id).second; c && c->group.isNotEmpty()) groups.insert (c->group); auto r = ids; if (groups.empty()) return r;
    for (auto& t : p.tracks) for (auto& c : t->clips) if (c.group.isNotEmpty() && groups.contains (c.group) && have.insert (c.id).second) r.push_back (c.id); return r;
}
void groupClips (Project& p, const std::vector<String>& ids, bool together) { const auto name = together ? newId() : String(); for (auto& id : withMates (p, ids)) if (auto* c = p.editClip (id).second) c->group = name; }
bool keepLocked (const Project& was, Project& now)
{
    struct Held { String track; const Clip* clip; }; std::map<String, Held> held; std::set<String> known, astray;
    for (auto& t : was.tracks) for (auto& c : t->clips) { known.insert (c.id); if (c.locked) held[c.id] = { t->id, &c }; }
    if (held.empty()) return false;

    auto unmoved = [] (const Clip& a, const Clip& b) { return a.start == b.start && a.offset == b.offset && a.length == b.length && a.speed == b.speed && a.reversed == b.reversed; };
    for (auto& t : now.tracks) for (auto& c : t->clips)
    {
        const auto h = held.find (c.id);
        if (h == held.end())
        {
            // A new clip that is locked is a piece of a locked one, since copies are not. A clip that was there before has just been locked itself.
            if (c.locked && ! known.contains (c.id)) astray.insert (c.id);
        }
        else if (! c.locked || (t->id == h->second.track && unmoved (c, *h->second.clip))) held.erase (h);
        else astray.insert (c.id);
    }
    // What is still held was moved, cut or removed. It goes back, unless its whole track is gone.
    std::erase_if (held, [&] (auto& h) { return now.track (h.second.track) == nullptr; });
    if (held.empty() && astray.empty()) return false;
    removeClips (now, { astray.begin(), astray.end() });
    for (auto& [id, h] : held) now.edit (h.track)->clips.push_back (*h.clip);
    return true;
}

void removeAndClose (Project& p, const std::vector<String>& ids)
{
    const std::set<String> chosen (ids.begin(), ids.end()); auto gone = [&] (const Clip& c) { return chosen.contains (c.id); };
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
