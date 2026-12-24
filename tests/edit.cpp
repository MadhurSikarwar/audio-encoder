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
