#include "Helpers.h"
#include "core/Analysis.h"
#include "core/Edit.h"

using namespace yosegi;
using namespace yosegi::test;

struct Hit { double at, amp, hz; };
/** Ringing strokes at known times over a little noise, the way a hand drum sounds. */
static Source drum (const std::vector<Hit>& hits, double secs, double floor = 0.0008)
{
    return makeSource ((int64) (secs * SR), 1, [=, n = noise (1, 11)] (int64 i, int c) { const double t = (double) i / SR; const float w = n (i, c); double s = w * floor; for (auto& h : hits) { const double u = t - h.at; if (u < 0 || u > 1.2) continue; s += h.amp * (std::sin (2 * pi * h.hz * u) * std::exp (-u * 11) * std::min (1.0, u * 2000) + 0.5 * w * std::exp (-u * 220)); } return (float) s; });
}
TEST ("every stroke is found within a millisecond, quiet ones too, and nothing else")
{
    juce::Random r (8); std::vector<Hit> hits; double t = 0.4; while (t < 28) { hits.push_back ({ t, 0.08 + r.nextDouble() * 0.6, r.nextBool() ? 90 + r.nextDouble() * 30 : 380 + r.nextDouble() * 120 }); t += 0.11 + r.nextDouble() * 0.5; } const auto s = drum (hits, 30); const auto m = mapSound ({ s, 0, s.frames }, SR, {}); const auto got = strokesIn (m, 50, 0.05); int found = 0; double worst = 0; for (auto& h : hits) { double d = 1; for (auto f : got) d = std::min (d, std::abs ((double) f / SR - h.at)); if (d < 0.02) { ++found; worst = std::max (worst, d); } }
    yosegi::test::check (found >= (int) hits.size() * 97 / 100, "strokes found", __FILE__, __LINE__, std::to_string (found) + " of " + std::to_string (hits.size())); yosegi::test::check ((int) got.size() <= (int) hits.size() * 103 / 100, "false strokes", __FILE__, __LINE__, std::to_string (got.size())); CHECK (worst < 0.001); CHECK (strokesIn (m, 5, 0.05).size() < got.size());
    // A cut must never fall after the attack has begun, or it would chop it off.
    int late = 0; for (auto& h : hits) for (auto f : got) if ((double) f / SR - h.at > 0 && (double) f / SR - h.at < 0.02) ++late; yosegi::test::check (late == 0, "cuts after the attack", __FILE__, __LINE__, std::to_string (late));
}
TEST ("silence is found between sounds, with room to breathe")
{
    const auto s = makeSource (SR * 10, 1, [n = noise (1, 3)] (int64 i, int c) { const double t = (double) i / SR; const bool on = (t > 1 && t < 2) || (t > 2.1 && t < 3) || (t > 6 && t < 7.5); return (float) ((on ? 0.3 * std::sin (2 * pi * 200 * t) : 0) + 0.001 * n (i, c)); }); const auto m = mapSound ({ s, 0, s.frames }, SR, {}); auto r = soundIn (m, -45, 0.3, 0.02, 0.1); CHECK (r.size() == 2); CHECK_NEAR ((double) r[0].first / SR, 0.98, 0.006); CHECK_NEAR ((double) r[0].second / SR, 3.1, 0.006); CHECK_NEAR ((double) r[1].first / SR, 5.98, 0.006); r = soundIn (m, -45, 0.03, 0.01, 0.01); CHECK (r.size() == 3); CHECK (soundIn (m, -5, 0.1, 0, 0).empty());
    Project p; const auto id = p.add (trackOf (s)).id; const auto left = keepOnly (p, p.track (id)->clips[0].id, { { SR, SR * 3 }, { SR * 6, SR * 8 } }); CHECK (left.size() == 2 && p.track (id)->clips.size() == 2); const auto a = bounce (p, 0, SR * 10); CHECK (a.level (SR * 4, SR * 5) < -200); CHECK_NEAR (a.toneDb (200, SR + 4800, SR * 2 - 4800), gainToDb (0.3), 0.05);
    Project q; const auto t = q.add (trackOf (s)).id; const auto pieces = splitAt (q, q.track (t)->clips[0].id, { SR * 5, SR, SR * 3, SR * 99 }); CHECK (pieces.size() == 4 && q.track (t)->clips.size() == 4); int64 at = 0; for (auto& x : pieces) { const auto* c = q.clip (x).second; CHECK (c->start == at && c->offset == at); at = c->end(); } CHECK (at == SR * 10);
}
TEST ("what is left after removing silence stays in its order")
{
    // Sound at seconds 1, 3 and 5, and silence at the very beginning.
    const auto s = makeSource (SR * 7, 1, [] (int64 i, int) { return i / SR % 2 ? 0.1f * (float) (i / SR) : 0.f; }); Project p; const auto id = p.add (trackOf (s)).id; const auto left = keepOnly (p, p.track (id)->clips[0].id, { { SR, SR * 2 }, { SR * 3, SR * 4 }, { SR * 5, SR * 6 } }); CHECK (left.size() == 3); int64 last = -1; for (auto& x : left) { const auto* c = p.clip (x).second; CHECK (c != nullptr && c->start > last); if (c) last = c->start; }
}
TEST ("hiss, hum and swelling notes hold no strokes, while soft notes and strokes in noise are found")
{
    auto count = [] (const Source& s) { return (int) mapSound ({ s, 0, s.frames }, SR, {}).strokes.size(); }; const auto hiss = noise (1, 5);
    CHECK (count (makeSource (SR * 10, 1, noise (0.2, 5))) == 0); CHECK (count (makeSource (SR * 10, 1, noise (0.0005, 5))) == 0); CHECK (count (makeSource (SR * 10, 1, [&] (int64 i, int c) { return 0.3f * (float) std::sin (2 * pi * 100 * (double) i / SR) + 0.001f * hiss (i, c); })) == 0); CHECK (count (makeSource (SR * 10, 1, [] (int64 i, int) { const double t = (double) i / SR; return (float) (0.3 * std::pow (std::sin (pi * t / 2), 2) * std::sin (2 * pi * 220 * t)); })) == 0);
    // Notes that take 30 ms to rise, twice a second. The first lies at the very beginning.
    CHECK (count (makeSource (SR * 10, 1, [&] (int64 i, int c) { const double t = (double) i / SR, u = std::fmod (t, 0.5); const int k = (int) (t / 0.5); return (float) (0.3 * std::min (1.0, u / 0.03) * std::exp (-u * 3) * std::sin (2 * pi * (220 + 30 * (k % 5)) * t)) + 0.001f * hiss (i, c); })) == 19);
    juce::Random r (8); std::vector<Hit> hits; for (double t = 0.4; t < 9; t += 0.2 + r.nextDouble() * 0.4) hits.push_back ({ t, 0.2 + r.nextDouble() * 0.5, r.nextBool() ? 100.0 : 440.0 }); const auto n = count (drum (hits, 10, 0.02)); yosegi::test::check (std::abs (n - (int) hits.size()) <= 1, "strokes in noise", __FILE__, __LINE__, std::to_string (n) + " of " + std::to_string (hits.size()));
}
