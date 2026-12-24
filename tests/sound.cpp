#include "Helpers.h"
#include "core/Room.h"

using namespace yosegi;
using namespace yosegi::test;

static double fallTime (const Audio& a, int64 from)
{
    // Schroeder's method: energy still to come, and the time it takes to drop from -5 to -25 dB, times three.
    std::vector<double> left ((size_t) (a.frames() - from) + 1); for (int64 i = a.frames() - 1; i >= from; --i) left[(size_t) (i - from)] = left[(size_t) (i - from) + 1] + (double) a.at (i) * a.at (i); size_t x = 0, y = 0; while (left[x] > left[0] * std::pow (10.0, -0.5)) ++x; y = x; while (left[y] > left[0] * std::pow (10.0, -2.5)) ++y; return 3.0 * (double) (y - x) / SR;
}
TEST ("rooms ring for as long as their size and materials say")
{
    const auto click = makeSource (SR * 6, 1, [] (int64 i, int) { return i == 100 ? 1.f : 0.f; }); double before = 0;
    for (auto [room, lo, hi] : { std::tuple { 0, 0.04, 0.3 }, { 1, 0.25, 1.0 }, { 3, 1.0, 2.6 }, { 4, 1.5, 3.2 }, { 5, 3.0, 7.0 } }) { const auto a = through (makeEffect (FxType::room, { { "room", room }, { "mix", 100 }, { "lowcut", 20 }, { "highcut", 20000 } }), click); const double t = fallTime (a, 100); yosegi::test::check (t > lo && t < hi && t > before, "room time", __FILE__, __LINE__, std::to_string (room) + ": " + std::to_string (t)); before = t; }
    const auto full = fallTime (through (makeEffect (FxType::room, { { "room", 3 }, { "mix", 100 } }), click), 100), half = fallTime (through (makeEffect (FxType::room, { { "room", 3 }, { "mix", 100 }, { "decay", 50 } }), click), 100); CHECK_NEAR (half / full, 0.5, 0.08);
}
TEST ("the room reverb is an exact convolution, in time with the dry sound")
{
    // An own recording with three known echoes has to give back exactly these echoes.
    const auto echoes = makeSource (SR, 2, [] (int64 i, int c) { return i == 0 ? 1.f : i == 700 ? (c ? 0.f : 0.5f) : i == 30000 ? (c ? 0.25f : 0.f) : 0.f; }), click = makeSource (SR * 2, 1, [] (int64 i, int) { return i == 5000 ? 0.5f : 0.f; }); auto e = makeEffect (FxType::room, { { "room", 8 }, { "mix", 100 }, { "lowcut", 20 }, { "highcut", 20000 } }); e.impulse = echoes; const auto a = through (e, click);
    auto peakNear = [&] (int64 at, int c) { float m = 0; for (int64 i = at - 3; i <= at + 3; ++i) m = std::max (m, std::abs (a.at (i, c))); return m; }; const double direct = peakNear (5000, 0); CHECK (direct > 0.2); CHECK_NEAR (peakNear (5700, 0) / direct, 0.5, 0.02); CHECK (peakNear (5700, 1) < direct * 0.02); CHECK_NEAR (peakNear (35000, 1) / direct, 0.25, 0.02);
    const auto dry = through (makeEffect (FxType::room, { { "mix", 0 } }), click); CHECK_NEAR (dry.at (5000), 0.5, 1e-6); CHECK (std::abs (dry.at (4999)) < 1e-6f);
}
TEST ("the guitar amp distorts more with gain, without harsh fold-back, and its speaker rounds off the top")
{
    const auto note = makeSource (SR, 1, tone (220, 0.1)); auto third = [&] (double model, double gain) { const auto a = through (makeEffect (FxType::amp, { { "model", model }, { "gain", gain }, { "cab", 0 } }), note); return a.toneDb (660, SR / 2, SR) - a.toneDb (220, SR / 2, SR); }; const double soft = third (0, 1), more = third (0, 9), lead = third (2, 6); CHECK (soft < -32); CHECK (more > soft + 12); CHECK (lead > -16);
    // 5 kHz makes harmonics above half the sample rate. They must not come back between the real ones.
    const auto high = through (makeEffect (FxType::amp, { { "model", 1 }, { "gain", 6 }, { "cab", 0 } }), makeSource (SR, 1, tone (5000, 0.2))); for (double hz : { 3000.0, 7000.0, 8000.0, 13000.0 }) CHECK (high.toneDb (hz, SR / 2, SR) < high.toneDb (5000, SR / 2, SR) - 55);
    auto through8k = [&] (double cab) { const auto s = makeSource (SR, 1, [] (int64 i, int) { return (float) (0.003 * (std::sin (2 * pi * 500 * (double) i / SR) + std::sin (2 * pi * 9000 * (double) i / SR))); }); const auto a = through (makeEffect (FxType::amp, { { "model", 0 }, { "gain", 0 }, { "cab", cab } }), s); return a.toneDb (9000, SR / 2, SR) - a.toneDb (500, SR / 2, SR); }; CHECK (through8k (3) < through8k (0) - 30);
    double lo = 99, hi = -99; for (int m = 0; m < 4; ++m) for (double g : { 2.0, 5.0, 8.0 }) { const double l = through (makeEffect (FxType::amp, { { "model", m }, { "gain", g } }), note).level (SR / 2, SR); lo = std::min (lo, l); hi = std::max (hi, l); } yosegi::test::check (hi - lo < 14 && hi < -3, "levels stay close", __FILE__, __LINE__, std::to_string (lo) + " to " + std::to_string (hi));
}
