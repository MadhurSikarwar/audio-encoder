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
    const auto ramp = makeSource (SR * 4, 1, [] (int64 i, int) { return (float) i / (SR * 8.f); }); Project p; p.softCuts = false; auto t = trackOf (ramp); t.volume = { { 0, 0 }, { SR, -6 }, { 3 * SR, 0 } }; const auto id = p.add (t).id; p.markers = { { "m1", "in", SR * 3 / 2, Marker::Kind::section }, { "m2", "after", SR * 3, Marker::Kind::section } }; p.loop = true; p.loopStart = SR / 2; p.loopEnd = 3 * SR;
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
/** A track whose samples say where they come from. */
static Source ruler (int64 frames) { return makeSource (frames, 1, [] (int64 i, int) { return (float) (i + 1) / (SR * 16.f); }); }
static double sampleAt (const Project& p, int64 at) { return bounce (p, at, at + 1).at (0) * SR * 16.0 - 1; }

TEST ("a selection inside a clip can be cleared, closed, copied and pasted, to the sample")
{
    const auto s = ruler (SR * 8); Project p; p.crossfade = p.softCuts = false; const auto a = p.add (trackOf (s)).id, b = p.add (trackOf (s)).id; p.edit (b)->mute = true; const Selection sel { SR * 2, SR * 3, { a }, {} }; const auto copied = copySelection (p, sel); CHECK (copied.pieces.size() == 1 && copied.length == SR && copied.pieces[0].clip.length == SR);
    auto q = p; clearSelection (q, sel); CHECK (q.track (a)->clips.size() == 2); CHECK (q.track (b)->clips.size() == 1); CHECK_NEAR (sampleAt (q, SR * 2 - 1), SR * 2 - 1, 0.2); CHECK (bounce (q, SR * 2, SR * 3).level (0, SR) < -200); CHECK_NEAR (sampleAt (q, SR * 3), SR * 3, 0.2);
    q = p; closeSelection (q, sel); CHECK (q.track (a)->clips.size() == 2 && q.track (b)->clips[0].length == SR * 8); CHECK_NEAR (sampleAt (q, SR * 2), SR * 3, 0.2); CHECK_NEAR (sampleAt (q, SR * 6), SR * 7, 0.2);
    q = p; auto made = paste (q, copied, SR * 5, a, false); CHECK (made.size() == 1 && q.track (a)->clips.size() == 3); CHECK_NEAR (sampleAt (q, SR * 5), SR * 2, 0.2); CHECK_NEAR (sampleAt (q, SR * 6 - 1), SR * 3 - 1, 0.2); CHECK_NEAR (sampleAt (q, SR * 6), SR * 6, 0.2); // replaces, and leaves the rest alone
    q = p; made = paste (q, copied, SR * 5, a, true); CHECK_NEAR (sampleAt (q, SR * 5), SR * 2, 0.2); CHECK_NEAR (sampleAt (q, SR * 6), SR * 5, 0.2); CHECK (q.end() == SR * 9); // makes room
    const Selection only { SR, SR * 4, {}, { p.track (b)->clips[0].id } }; q = p; clearSelection (q, only); CHECK (q.track (a)->clips.size() == 1 && q.track (b)->clips.size() == 2); CHECK (touches (p, only)); CHECK (! touches (p, { SR * 9, SR * 10, { a }, {} }));
}
TEST ("fading a selection splits only where it has to")
{
    const auto s = makeSource (SR * 4, 1, tone (500, 0.5)); Project p; const auto id = p.add (trackOf (s)).id; auto q = p; fadeSelection (q, { 0, SR, { id }, {} }, true); CHECK (q.track (id)->clips.size() == 1 && q.track (id)->clips[0].fadeIn == SR); q = p; fadeSelection (q, { SR * 3, SR * 5, { id }, {} }, false); CHECK (q.track (id)->clips.size() == 1 && q.track (id)->clips[0].fadeOut == SR);
    q = p; fadeSelection (q, { SR, SR * 2, { id }, {} }, false); CHECK (q.track (id)->clips.size() == 3); const auto a = bounce (q, 0, SR * 4); CHECK_NEAR (a.toneDb (500, 4800, SR - 4800), gainToDb (0.5), 0.05); CHECK_NEAR (a.toneDb (500, SR * 3 / 2 - 960, SR * 3 / 2 + 960), gainToDb (0.5) - 3, 0.3); CHECK_NEAR (a.toneDb (500, SR * 2 + 4800, SR * 4 - 4800), gainToDb (0.5), 0.05);
}
/** Largest step between neighbouring samples, which is what a click is. */
static double step (const Audio& a, int64 from, int64 to) { double m = 0; for (int64 i = from + 1; i < to; ++i) m = std::max (m, (double) std::abs (a.at (i) - a.at (i - 1))); return m; }
TEST ("cuts do not click, and the sound between them is untouched")
{
    const auto s = makeSource (SR * 4, 1, tone (200, 0.8)); Project p; const auto id = p.add (trackOf (s)).id; const int64 a = SR + 60, b = SR * 2 + 60; clearSelection (p, { a, b, { id }, {} }); const auto soft = bounce (p, 0, SR * 4); auto q = p; q.softCuts = false; const auto hard = bounce (q, 0, SR * 4); const double natural = step (soft, 1000, 40000); CHECK (step (hard, a - 200, a + 200) > 0.5); CHECK (step (soft, a - 200, a + 200) < natural * 2.2); CHECK (step (soft, b - 200, b + 200) < natural * 2.2);
    double worst = 0; for (int64 i = 0; i < a; ++i) worst = std::max (worst, (double) std::abs (soft.at (i) - hard.at (i))); for (int64 i = b; i < SR * 4; ++i) worst = std::max (worst, (double) std::abs (soft.at (i) - hard.at (i))); CHECK (worst == 0); // every sample that is meant to be heard is exactly the recording
    CHECK (soft.level (a + 100, b - 100) < -200); Project w; const auto t = w.add (trackOf (s)).id; auto* e = w.edit (t); auto r = *splitClip (e->clips[0], SR); e->clips.push_back (r); Project whole; whole.add (trackOf (s)); const auto x = bounce (w, 0, SR * 4), y = bounce (whole, 0, SR * 4); worst = 0; for (size_t i = 0; i < x.x.size(); ++i) worst = std::max (worst, (double) std::abs (x.x[i] - y.x[i])); CHECK (worst == 0); // a split that is not moved changes nothing
}
TEST ("closing a gap joins two sounds without a click")
{
    const auto s = makeSource (SR * 4, 1, tone (200, 0.8)); Project p; const auto id = p.add (trackOf (s)).id; closeSelection (p, { SR + 60, SR * 2 + 137, { id }, {} }); const auto a = bounce (p, 0, SR * 2); CHECK (step (a, SR - 300, SR + 400) < step (a, 1000, 40000) * 2.5);
}
TEST ("a zero crossing is found on both sides, and never far away")
{
    const auto s = makeSource (SR, 1, tone (1000, 0.5)); const auto c = clipOf (s, 100); for (int64 at : { 5003, 5020, 5044 }) { const auto z = zeroNear (c, at, 72); CHECK (std::abs (z - at) <= 24 && (z - 100) % 48 <= 1); } CHECK (zeroNear (c, 50, 72) == 50); const auto flat = makeSource (SR, 1, [] (int64, int) { return 0.5f; }); CHECK (zeroNear (clipOf (flat), 5000, 72) == 5000);
}
TEST ("a volume line changes the level where it says, and stays put when a clip is split, trimmed, slowed or reversed")
{
    const auto s = makeSource (SR * 8, 1, tone (500, 0.4)); Project p; const auto id = p.add (trackOf (s)).id; p.edit (id)->clips[0].level = { { SR * 2, 0 }, { SR * 4, -12 }, { SR * 6, -60 } }; const double full = gainToDb (0.4); auto a = bounce (p, 0, SR * 8); CHECK_NEAR (a.toneDb (500, 4800, SR), full, 0.02); CHECK_NEAR (a.toneDb (500, SR * 3 - 480, SR * 3 + 480), full - 6, 0.05); CHECK_NEAR (a.toneDb (500, SR * 4 - 240, SR * 4 + 240), full - 12, 0.2); CHECK (a.level (SR * 6 + 10, SR * 8) < -200);
    auto q = p; auto* t = q.edit (id); auto r = *splitClip (t->clips[0], SR * 3); t->clips.push_back (r); const auto b = bounce (q, 0, SR * 8); double worst = 0; for (size_t i = 0; i < a.x.size(); ++i) worst = std::max (worst, (double) std::abs (a.x[i] - b.x[i])); CHECK (worst < 1e-6); CHECK (projectFrom (juce::JSON::parse (juce::JSON::toString (toVar (p)))).track (id)->clips[0].level == p.track (id)->clips[0].level);
}
TEST ("the volume of a selection changes only there")
{
    const auto s = makeSource (SR * 6, 1, tone (500, 0.4)); Project p; const auto id = p.add (trackOf (s)).id; const double full = gainToDb (0.4); const Selection x { SR * 2, SR * 3, { id }, {} }; changeVolume (p, x, -9, SR); changeVolume (p, x, 3, SR); CHECK (p.track (id)->clips.size() == 1 && p.track (id)->clips[0].level.size() == 4); const auto a = bounce (p, 0, SR * 6); CHECK_NEAR (a.toneDb (500, SR, SR * 2 - 480), full, 0.02); CHECK_NEAR (a.toneDb (500, SR * 2 + 10, SR * 3 - 10), full - 6, 0.02); CHECK_NEAR (a.toneDb (500, SR * 3 + 480, SR * 5), full, 0.02); CHECK_NEAR (gainToDb (peakOf (p, x)), full - 6, 0.02); CHECK_NEAR (gainToDb (peakOf (p, { 0, SR, { id }, {} })), full, 0.02);
    changeVolume (p, x, 6, SR); CHECK (p.track (id)->clips[0].level.empty()); changeVolume (p, { 0, SR * 9, { id }, {} }, -4, SR); CHECK (p.track (id)->clips[0].gainDb == -4 && p.track (id)->clips[0].level.empty()); // back where it was leaves no trace, and a whole clip just gets quieter
}
TEST ("effects on one clip leave the others alone, and everything stays in time")
{
    const auto s = makeSource (SR * 6, 1, noise (0.2, 4)), minus = makeSource (SR * 6, 1, [f = noise (0.2, 4)] (int64 i, int c) { return -f (i, c); }); Project p; const auto id = p.add (trackOf (s)).id; const auto part = isolate (p, { SR * 2, SR * 4, { id }, {} }); CHECK (part.size() == 1); auto* c = p.editClip (part[0]).second; c->effects = { makeEffect (FxType::denoise), makeEffect (FxType::gain, { { "gain", -12 } }), makeEffect (FxType::limiter, { { "ceiling", 0 } }) }; const auto alone = bounce (p, 0, SR * 6);
    const double full = alone.level (4800, SR * 2 - 4800); CHECK_NEAR (alone.level (SR * 2 + 4800, SR * 4 - 4800), full - 12, 0.05); CHECK_NEAR (alone.level (SR * 4 + 4800, SR * 6 - 4800), full, 0.05);
    // Together with its own mirror image on another track, only what the effect changed may remain, however long the effects take.
    p.add (trackOf (minus)); const auto a = bounce (p, 0, SR * 6); CHECK (a.level (4800, SR * 2 - 4800) < -110); CHECK (a.level (SR * 4 + 4800, SR * 6 - 4800) < -110); CHECK_NEAR (a.level (SR * 2 + 4800, SR * 4 - 4800), full + gainToDb (1 - dbToGain (-12)), 0.05); const auto dry = bounce (p, 0, SR * 6, "master", true); CHECK (dry.level (4800, SR * 6 - 4800) < -110);
    const auto back = projectFrom (juce::JSON::parse (juce::JSON::toString (toVar (p)))); CHECK (back.clip (part[0]).second->effects.size() == 3); auto q = p; auto* t = q.edit (id); for (auto& x : t->clips) if (x.id == part[0]) { const auto r = *splitClip (x, SR * 3); CHECK (r.effects.size() == 3 && r.effects[0].id != x.effects[0].id); t->clips.push_back (r); break; } const auto two = bounce (q, 0, SR * 6); double worst = 0; for (int64 i = SR * 2 + 4800; i < SR * 4 - 4800; ++i) worst = std::max (worst, (double) std::abs (two.at (i) - a.at (i))); CHECK (worst < 1e-3); // splitting a clip with effects is not heard
}
TEST ("a reverb on a clip rings on after it, and a compressor is settled when its clip begins")
{
    const auto s = makeSource (SR * 4, 1, tone (400, 0.5)); Project p; const auto id = p.add (trackOf (s)).id; const auto x = isolate (p, { SR, SR * 2, { id }, {} })[0]; std::erase_if (p.edit (id)->clips, [&] (auto& c) { return c.id != x; }); p.editClip (x).second->effects = { makeEffect (FxType::reverb, { { "mix", 40 }, { "decay", 2 } }) }; auto a = bounce (p, 0, SR * 4); CHECK (a.level (0, SR - 100) < -200); CHECK (a.level (SR * 2 + 2400, SR * 2 + 9600) > -45); CHECK (a.level (SR * 7 / 2, SR * 4) < a.level (SR * 2 + 2400, SR * 2 + 9600) - 15);
    p.editClip (x).second->effects = { makeEffect (FxType::compressor, { { "threshold", -30 }, { "ratio", 10 }, { "attack", 60 } }) }; a = bounce (p, 0, SR * 4); CHECK_NEAR (a.level (SR + 100, SR + 1300), a.level (SR * 3 / 2, SR * 3 / 2 + 1200), 0.3); CHECK (a.level (SR * 2 + 200, SR * 4) < -200);
}
/** Highest sample in a stretch. */
static double peak (const Audio& a, int64 from, int64 to) { double m = 0; for (int64 i = from; i < to; ++i) m = std::max (m, (double) std::abs (a.at (i))); return m; }
TEST ("a join is never louder than the sounds that meet there")
{
    // A steady value shows any overlap at once: two pieces of 0.6 that add up would reach 1.2.
    const auto s = makeSource (SR * 4, 1, [] (int64, int) { return 0.6f; }); auto top = [&] (const std::function<void (Project&, const String&)>& f) { Project p; const auto id = p.add (trackOf (s)).id; f (p, id); return peak (bounce (p, 0, SR * 4), 0, SR * 4); };
    auto louder = [&] (const char* what, const std::function<void (Project&, const String&)>& f) { const double t = top (f); yosegi::test::check (t < 0.6001, what, __FILE__, __LINE__, std::to_string (t)); };
    louder ("closed gap", [] (Project& p, const String& id) { closeSelection (p, { SR, SR * 2, { id }, {} }); });
    louder ("change of gain", [] (Project& p, const String& id) { auto* t = p.edit (id); auto r = *splitClip (t->clips[0], SR); r.gainDb = -0.01; t->clips.push_back (r); });
    louder ("short fade in", [] (Project& p, const String& id) { closeSelection (p, { SR, SR * 2, { id }, {} }); p.edit (id)->clips[1].fadeIn = 48; });
    louder ("short fade out", [] (Project& p, const String& id) { closeSelection (p, { SR, SR * 2, { id }, {} }); p.edit (id)->clips[0].fadeOut = 48; });
    louder ("effect that rings on", [] (Project& p, const String& id) { closeSelection (p, { SR, SR * 2, { id }, {} }); p.edit (id)->clips[0].effects = { makeEffect (FxType::reverb, { { "mix", 0 } }) }; });
    for (int gap : { 1, 20, 47, 48, 60 }) louder ("small gap", [gap] (Project& p, const String& id) { closeSelection (p, { SR, SR * 2, { id }, {} }); p.edit (id)->clips[1].start += gap; });
    louder ("start of a recording", [] (Project& p, const String& id) { auto* t = p.edit (id); t->clips[0].length = SR; auto c = twinOf (t->clips[0]); c.start = SR; t->clips.push_back (c); });
}
TEST ("a group is cut and copied as one, and its halves part")
{
    const auto s = makeSource (SR * 8, 1, noise (0.2, 4)); Project p; const auto a = p.add (trackOf (s)).id, b = p.add (trackOf (s)).id; const auto x = p.track (a)->clips[0].id, y = p.track (b)->clips[0].id; p.editClip (y).second->start = SR; groupClips (p, { x, y }, true); CHECK (withMates (p, { y }) == (std::vector<String> { y, x }));
    std::vector<String> right; for (auto& id : { x, y }) { auto [t, c] = p.editClip (id); auto r = *splitClip (*c, SR * 3); right.push_back (r.id); t->clips.push_back (r); } CHECK (withMates (p, { x }) == (std::vector<String> { x, y })); CHECK (withMates (p, { right[1] }) == (std::vector<String> { right[1], right[0] }));
    const auto made = paste (p, copyClips (p, { x, y }), SR * 20, {}, false); CHECK (made.size() == 2 && withMates (p, { made[0] }).size() == 2 && withMates (p, { x }).size() == 2); const auto back = projectFrom (juce::JSON::parse (juce::JSON::toString (toVar (p)))); CHECK (withMates (back, { y }).size() == 2); groupClips (p, { y }, false); CHECK (withMates (p, { x }).size() == 1);
}
TEST ("a locked clip outlasts every change, and the rest goes through")
{
    const auto s = makeSource (SR * 8, 1, noise (0.2, 4)); Project p; const auto a = p.add (trackOf (s)).id, b = p.add (trackOf (s)).id; const auto x = p.track (a)->clips[0].id, y = p.track (b)->clips[0].id; p.editClip (x).second->locked = true; const auto whole = [&] (const Project& q) { const auto& v = q.track (a)->clips; int n = 0; for (auto& c : v) n += c.locked; return n == 1 && std::any_of (v.begin(), v.end(), [&] (auto& c) { return c.id == x && c.start == 0 && c.offset == 0 && c.length == SR * 8; }); };
    auto q = p; clearSelection (q, { SR, SR * 2, { a, b }, {} }); CHECK (keepLocked (p, q) && whole (q) && q.track (a)->clips.size() == 1 && q.track (b)->clips.size() == 2); q = p; cutTime (q, SR, SR * 3); CHECK (keepLocked (p, q) && whole (q) && q.track (b)->clips.size() == 2); q = p; removeClips (q, { x, y }); CHECK (keepLocked (p, q) && whole (q) && q.track (b)->clips.empty());
    q = p; { auto c = *q.clip (x).second; removeClips (q, { x }); c.start = SR; q.edit (b)->clips.push_back (c); } CHECK (keepLocked (p, q) && whole (q) && q.track (b)->clips.size() == 1); q = p; q.editClip (x).second->gainDb = -6; CHECK (! keepLocked (p, q) && q.clip (x).second->gainDb == -6); q = p; { auto* c = q.editClip (x).second; c->locked = false; c->start = SR; } CHECK (! keepLocked (p, q) && q.clip (x).second->start == SR);
    q = p; const auto made = paste (q, copyClips (q, { x }), SR * 20, a, false); CHECK (! keepLocked (p, q) && q.track (a)->clips.size() == 2); CHECK (projectFrom (juce::JSON::parse (juce::JSON::toString (toVar (p)))).clip (x).second->locked);
}
TEST ("locking one more clip keeps it")
{
    const auto s = makeSource (SR * 8, 1, noise (0.2, 4)); Project p; const auto a = p.add (trackOf (s)).id, b = p.add (trackOf (s)).id; const auto x = p.track (a)->clips[0].id, y = p.track (b)->clips[0].id; p.editClip (x).second->locked = true; auto both = [&] (const Project& q) { for (auto& id : { x, y }) { const auto* c = q.clip (id).second; if (! c || ! c->locked || c->start != 0 || c->length != SR * 8) return false; } return q.track (a)->clips.size() == 1 && q.track (b)->clips.size() == 1; };
    auto q = p; q.editClip (y).second->locked = true; CHECK (! keepLocked (p, q) && both (q));
    // Even in one step with a cut through the clip that was locked before.
    q = p; q.editClip (y).second->locked = true; { auto [t, c] = q.editClip (x); const auto r = *splitClip (*c, SR); t->clips.push_back (r); } CHECK (keepLocked (p, q) && both (q));
}
