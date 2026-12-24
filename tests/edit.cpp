#include "Helpers.h"
#include "core/Edit.h"

using namespace yosegi;
using namespace yosegi::test;

TEST ("crossfades keep the level across an overlap, and layered clips still add up")
{
    const auto a = makeSource (SR * 2, 1, noise (0.3, 1)), b = makeSource (SR * 2, 1, noise (0.3, 2)); Project p; auto t = trackOf (a); t.clips.push_back (clipOf (b, SR)); const auto id = p.add (t).id;
    const double want = bounce (p, 0, SR).level (4800, SR - 4800); auto r = bounce (p, 0, SR * 3); for (int i = 0; i < 5; ++i) CHECK_NEAR (r.level (SR + i * SR / 5, SR + (i + 1) * SR / 5), want, 0.4);
    CHECK_NEAR (r.at (0), bounce (p, 0, 10).at (0), 1e-6); p.crossfade = false; CHECK_NEAR (bounce (p, 0, SR * 3).level (SR + 4800, SR * 2 - 4800), want + 3.01, 0.3);
    p.crossfade = true; auto* e = p.edit (id); e->clips[1].start = SR / 2; e->clips[1].length = SR; const auto inside = playedClips (*p.track (id), true); CHECK (inside[0].fadeOut == 0 && inside[1].fadeIn == 0);
}
TEST ("deleting clips closes the gap on their own track only")
{
    const auto s = makeSource (SR, 1, tone (440)); Project p; Track t = makeTrack ("a", 0); for (int i = 0; i < 4; ++i) t.clips.push_back (clipOf (s, i * SR)); t.clips[3].start = 4 * SR; const auto id = p.add (t).id; const auto other = p.add (trackOf (s, 3 * SR)).id;
    removeAndClose (p, { t.clips[1].id }); const auto& c = p.track (id)->clips; CHECK (c.size() == 3); CHECK (c[0].start == 0); CHECK (c[1].start == SR); CHECK (c[2].start == 3 * SR); CHECK (p.track (other)->clips[0].start == 3 * SR);
}
TEST ("time can be cut out of, and pushed into, the whole project")
{
    const auto ramp = makeSource (SR * 4, 1, [] (int64 i, int) { return (float) i / (SR * 8.f); }); Project p; auto t = trackOf (ramp); t.volume = { { 0, 0 }, { SR, -6 }, { 3 * SR, 0 } }; const auto id = p.add (t).id; p.markers = { { "m1", "in", SR * 3 / 2, Marker::Kind::section }, { "m2", "after", SR * 3, Marker::Kind::section } }; p.loop = true; p.loopStart = SR / 2; p.loopEnd = 3 * SR;
    cutTime (p, SR, 2 * SR); CHECK (p.end() == 3 * SR); CHECK (p.markers.size() == 1 && p.markers[0].frame == 2 * SR); CHECK (p.loopEnd == 2 * SR); CHECK (p.track (id)->volume.size() == 2); p.edit (id)->volume.clear(); auto a = bounce (p, 0, 3 * SR); CHECK_NEAR (a.at (SR - 1), (SR - 1) / (SR * 8.0), 1e-6); CHECK_NEAR (a.at (SR), 2 * SR / (SR * 8.0), 1e-6);
    insertTime (p, SR, SR); CHECK (p.end() == 4 * SR); a = bounce (p, 0, 4 * SR); CHECK (a.at (SR + 100) == 0.f); CHECK_NEAR (a.at (2 * SR), 2 * SR / (SR * 8.0), 1e-6); CHECK (p.markers[0].frame == 3 * SR);
}
static Media mediaOf (const Source& s, const String& name) { Media m; m.id = newId(); m.name = name; m.kind = Media::Kind::recording; m.source = s; return m; }

TEST ("passes of a loop become takes that all start at the loop")
{
    // Every sample says when it was recorded, so the wrong stretch cannot go unnoticed.
    const auto file = makeSource (SR * 3 + 1000, 1, [] (int64 i, int) { return (float) i / (SR * 8.f); }); Project p; const auto id = p.add (makeTrack ("t", 0)).id; const auto made = placeRecording (p, { id, mediaOf (file, "Loop"), SR - 700, 0, 0, SR, 2 * SR, SR });
    const auto* c = p.clip (made).second; CHECK (c != nullptr); CHECK (c->takes.size() == 3); CHECK (c->start == SR && c->length == SR); CHECK (c->take == 2);
    for (int k = 0; k < 3; ++k) { *p.editClip (made).second = withTake (*p.clip (made).second, k, file, file); const auto a = bounce (p, SR, SR + 100); CHECK_NEAR (a.at (50), (700 + k * SR + 50) / (SR * 8.0), 1e-6); }
    const auto back = projectFrom (juce::JSON::parse (juce::JSON::toString (toVar (p)))); CHECK (back.clip (made).second->takes == p.clip (made).second->takes); CHECK (back.clip (made).second->take == 2);
}
TEST ("punching in replaces only the chosen stretch and keeps the old audio as a take")
{
    const auto old = makeSource (SR * 4, 1, tone (300, 0.4)), fresh = makeSource (SR * 3, 1, tone (2000, 0.4)); Project p; const auto id = p.add (trackOf (old)).id; const auto made = placeRecording (p, { id, mediaOf (fresh, "New"), SR / 2, SR, 2 * SR, 0, 0, SR });
    const auto a = bounce (p, 0, 4 * SR); CHECK_NEAR (a.toneDb (300, 4800, SR - 2400), gainToDb (0.4), 0.1); CHECK (a.toneDb (2000, 4800, SR - 2400) < -80); CHECK_NEAR (a.toneDb (2000, SR + 2400, 2 * SR - 2400), gainToDb (0.4), 0.1); CHECK (a.toneDb (300, SR + 2400, 2 * SR - 2400) < -80); CHECK_NEAR (a.toneDb (300, 2 * SR + 2400, 4 * SR - 4800), gainToDb (0.4), 0.1);
    float jump = 0; for (int64 i = SR - 2000; i < SR + 2000; ++i) jump = std::max (jump, std::abs (a.at (i) - a.at (i - 1))); CHECK (jump < 0.12f); // no click at the join
    const auto c = *p.clip (made).second; CHECK (c.takes.size() == 2 && c.take == 1); *p.editClip (made).second = withTake (c, 0, old, old); const auto b = bounce (p, 0, 4 * SR), was = [&] { Project q; q.add (trackOf (old)); return bounce (q, 0, 4 * SR); }(); double worst = 0; for (int64 i = SR + 2000; i < 2 * SR - 2000; ++i) worst = std::max (worst, (double) std::abs (b.at (i) - was.at (i))); CHECK (worst < 1e-5); // the old take is back in its own place
}
TEST ("pieces of different takes join without a click")
{
    const auto one = makeSource (SR * 2, 1, tone (220, 0.5)), two = makeSource (SR * 2, 1, [] (int64 i, int) { return 0.5f * (float) std::cos (2 * pi * 220 * (double) i / SR); }); Project p; const auto id = p.add (makeTrack ("t", 0)).id; const auto m1 = mediaOf (one, "a"), m2 = mediaOf (two, "b"); placeRecording (p, { id, m1, 0, 0, 0, 0, 0, SR }); const auto made = placeRecording (p, { id, m2, 0, 0, 0, 0, 0, SR }); CHECK (p.clip (made).second->takes.size() == 2);
    auto* t = p.edit (id); auto right = *splitClip (t->clips[0], SR); right = withTake (right, 0, one, one); t->clips.push_back (right); const auto a = bounce (p, 0, 2 * SR); float jump = 0; for (int64 i = 1000; i < 2 * SR - 1000; ++i) jump = std::max (jump, std::abs (a.at (i) - a.at (i - 1))); CHECK (jump < 0.03f); CHECK_NEAR (a.at (SR + 5000), one.frames ? 0.5 * std::sin (2 * pi * 220 * (SR + 5000) / SR) : 0, 1e-4);
}
