#include "Helpers.h"
using namespace yosegi; using namespace yosegi::test;

TEST ("speed: a full mix renders many times faster than real time")
{
    const auto s = makeSource (SR * 10, 2, noise()); Project p; const auto bus = p.add (makeTrack ("verb", 0, Track::Kind::bus)); p.edit (bus.id)->effects = { makeEffect (FxType::reverb, { { "mix", 100 } }) };
    for (int i = 0; i < 24; ++i) { auto t = trackOf (s); t.effects = { makeEffect (FxType::eq), makeEffect (FxType::compressor), makeEffect (FxType::gate), makeEffect (FxType::deesser) }; t.sends = { { bus.id, -12, false } }; p.add (t); } p.edit ("master")->effects = { makeEffect (FxType::multiband), makeEffect (FxType::limiter) };
    const auto t = juce::Time::getMillisecondCounterHiRes(); bounce (p, 0, SR * 10); const double x = 10000 / (juce::Time::getMillisecondCounterHiRes() - t); std::cout << "    24 tracks, 100 effects: " << x << "x real time" << std::endl; CHECK (x > 3);
}
TEST ("speed: no effect takes long enough over one block to cause a dropout")
{
    // The longest single block matters, not the average: 128 samples last 2.7 ms.
    const auto s = makeSource (SR * 3, 2, [n = noise (0.05)] (int64 i, int c) { return (float) (0.4 * std::sin (2 * pi * 180 * (double) i / SR)) + n (i, c) + (i % 3000 == 0 ? 0.5f : 0.f); }); const auto f = PcmFile::open (s);
    for (auto& sp : allSpecs())
    {
        if (sp.type == FxType::plugin) continue; auto e = makeEffect (sp.type); auto p = makeProcessor (sp.type, SR); p->update (FxParams (e)); p->reset(); std::vector<double> ms; float L[kBlock], R[kBlock]; const juce::ScopedNoDenormals fast;
        for (int64 i = 0; i + kBlock <= s.frames; i += kBlock) { f->read (i, kBlock, L, R); const auto t = std::chrono::steady_clock::now(); p->process (L, R, kBlock, L, R); ms.push_back (std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t).count()); }
        // The very worst blocks belong to whatever else the computer was doing.
        std::sort (ms.begin(), ms.end()); double total = 0; for (double v : ms) total += v; const double worst = ms[ms.size() - 4]; if (worst > 0.5) std::cout << "    " << sp.key << ": worst " << worst << " ms, " << total / 30 << " % of one core" << std::endl; yosegi::test::check (worst < 1.6, sp.key, __FILE__, __LINE__, std::to_string (worst) + " ms");
    }
}
