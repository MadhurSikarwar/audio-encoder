#include "Helpers.h"
#include "core/Edit.h"
#include "core/Tempo.h"

using namespace yosegi;
using namespace yosegi::test;

TEST ("bars and beats run through tempo changes")
{
    Project p; CHECK (TempoMap (p).empty()); p.bpm = 120; p.beatOffset = 1000; p.tempos = { { 1000 + 4 * SR, 60, 3 } }; const TempoMap m (p); auto pos = m.position (1000 + SR / 2); CHECK (pos.bar == 0 && pos.beat == 1); pos = m.position (1000 + 4 * SR - 10); CHECK (pos.bar == 1 && pos.beat == 3); pos = m.position (1000 + 4 * SR); CHECK (pos.bar == 2 && pos.beat == 0); pos = m.position (1000 + 7 * SR); CHECK (pos.bar == 3 && pos.beat == 0); CHECK (m.position (0).bar == -1);
    CHECK_NEAR (m.frameOf (1), 1000 + 2 * SR, 1e-6); CHECK_NEAR (m.frameOf (3, 1), 1000 + 8 * SR, 1e-6); int lines = 0, bars = 0; m.grid (1000, 1000 + 7 * SR + 1, 10, [&] (double, bool bar) { ++lines; bars += bar; }); CHECK (lines == 8 + 4); CHECK (bars == 2 + 2); CHECK_NEAR (m.nearest (1000 + 4 * SR + 90, 100, SR * 2), 1000 + 4 * SR, 1e-6);
    setTempo (p, 1000 + 5 * SR, 90, 4); CHECK (p.bpm == 120 && p.tempos[0].bpm == 90); setTempo (p, 2000, 100, 4); CHECK (p.bpm == 100 && p.tempos[0].bpm == 90);
    const auto back = projectFrom (juce::JSON::parse (juce::JSON::toString (toVar (p)))); CHECK (back.tempos == p.tempos); cutTime (p, SR * 3, SR * 5); CHECK (p.tempos.size() == 1 && p.tempos[0].frame == SR * 3);
}
TEST ("the tempo can follow someone who speeds up")
{
    std::vector<int64> beats; double t = 0.3, len = 0.6; juce::Random r (4); while (t < 60) { beats.push_back ((int64) (t * SR + (r.nextDouble() - 0.5) * 100)); t += len; len *= 0.998; } Project p; followBeats (p, beats); CHECK (p.tempos.size() > 3); const TempoMap m (p); double worst = 0; int64 bar = 0; for (size_t i = 0; i + 4 < beats.size(); i += 4, ++bar) worst = std::max (worst, std::abs (m.frameOf (bar) - (double) beats[i])); CHECK (worst < 0.012 * SR); CHECK (m.at (50.0 * SR).bpm > 115);
    std::vector<int64> steady; for (int i = 0; i < 64; ++i) steady.push_back (i * SR / 2); followBeats (p, steady); CHECK (p.tempos.empty()); CHECK_NEAR (p.bpm, 120, 1e-9);
}
TEST ("a synced delay repeats on the beat, before and after a tempo change")
{
    // One click in each tempo: the echo of an eighth note comes after 250 ms at 120 BPM and 500 ms at 60 BPM.
    const auto s = makeSource (SR * 6, 1, [] (int64 i, int) { return i == SR || i == SR * 4 ? 0.8f : 0.f; }); Project p; p.bpm = 120; p.tempos = { { SR * 2, 60, 4 } }; auto t = trackOf (s); t.effects = { makeEffect (FxType::delay, { { "mix", 50 }, { "feedback", 0 }, { "time", 777 }, { "sync", 6 } }) }; p.add (t); const auto a = bounce (p, 0, SR * 6);
    auto echo = [&] (int64 from, int64 to) { int64 best = from; for (int64 i = from; i < to; ++i) if (std::abs (a.at (i)) > std::abs (a.at (best))) best = i; return best; }; CHECK (std::abs (echo (SR + 100, SR * 2) - (SR + SR / 4)) < 12); CHECK (std::abs (echo (SR * 4 + 100, SR * 5) - (SR * 4 + SR / 2)) < 12);
}
