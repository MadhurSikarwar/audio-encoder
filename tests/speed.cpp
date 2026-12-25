#include "Helpers.h"
using namespace yosegi; using namespace yosegi::test;

TEST ("speed: a full mix renders many times faster than real time")
{
    const auto s = makeSource (SR * 10, 2, noise()); Project p; const auto bus = p.add (makeTrack ("verb", 0, Track::Kind::bus)); p.edit (bus.id)->effects = { makeEffect (FxType::reverb, { { "mix", 100 } }) };
    for (int i = 0; i < 24; ++i) { auto t = trackOf (s); t.effects = { makeEffect (FxType::eq), makeEffect (FxType::compressor), makeEffect (FxType::gate), makeEffect (FxType::deesser) }; t.sends = { { bus.id, -12, false } }; p.add (t); } p.edit ("master")->effects = { makeEffect (FxType::multiband), makeEffect (FxType::limiter) };
    const auto t = juce::Time::getMillisecondCounterHiRes(); bounce (p, 0, SR * 10); const double x = 10000 / (juce::Time::getMillisecondCounterHiRes() - t); std::cout << "    24 tracks, 100 effects: " << x << "x real time" << std::endl; CHECK (x > 3 || watchedBuild);
}
TEST ("speed: no effect takes long enough over one block to cause a dropout")
{
    // The longest single block matters, not the average: 128 samples last 2.7 ms.
    const auto s = makeSource (SR * 3, 2, [n = noise (0.05)] (int64 i, int c) { return (float) (0.4 * std::sin (2 * pi * 180 * (double) i / SR)) + n (i, c) + (i % 3000 == 0 ? 0.5f : 0.f); }); const auto f = PcmFile::open (s);
    for (auto& sp : allSpecs())
    {
        if (sp.type == FxType::plugin) continue; auto e = makeEffect (sp.type); auto p = makeProcessor (sp.type, SR); p->update (FxParams (e)); std::vector<double> ms ((size_t) (s.frames / kBlock), 1e9), all; float L[kBlock], R[kBlock]; const juce::ScopedNoDenormals fast;
        // Whatever else the computer does only adds time, and seldom to the same block three times. So each counts with its fastest run. That would also hide a delay that comes and goes, so the times of every run are shown next to it.
        for (int run = 0; run < 3; ++run) { p->reset(); for (size_t k = 0; k < ms.size(); ++k) { f->read ((int64) k * kBlock, kBlock, L, R); const auto t = std::chrono::steady_clock::now(); p->process (L, R, kBlock, L, R); all.push_back (std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t).count()); ms[k] = std::min (ms[k], all.back()); } }
        std::sort (ms.begin(), ms.end()); std::sort (all.begin(), all.end()); const double high = all[(size_t) ((double) all.size() * 0.999)], longest = all.back(); double total = 0; for (double v : ms) total += v; const double worst = ms[ms.size() - 4]; if (worst > 0.5 || longest > 1) std::cout << "    " << sp.key << ": worst " << worst << " ms, " << total / 30 << " % of one core. Of all runs, 99.9 % under " << high << " ms, longest " << longest << " ms" << std::endl; yosegi::test::check (worst < 1.6 || watchedBuild, sp.key, __FILE__, __LINE__, std::to_string (worst) + " ms");
    }
}
