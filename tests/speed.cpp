#include "Helpers.h"
using namespace yosegi; using namespace yosegi::test;

TEST ("speed: a full mix renders many times faster than real time")
{
    const auto s = makeSource (SR * 10, 2, noise()); Project p; const auto bus = p.add (makeTrack ("verb", 0, Track::Kind::bus)); p.edit (bus.id)->effects = { makeEffect (FxType::reverb, { { "mix", 100 } }) };
    for (int i = 0; i < 24; ++i) { auto t = trackOf (s); t.effects = { makeEffect (FxType::eq), makeEffect (FxType::compressor), makeEffect (FxType::gate), makeEffect (FxType::deesser) }; t.sends = { { bus.id, -12, false } }; p.add (t); } p.edit ("master")->effects = { makeEffect (FxType::multiband), makeEffect (FxType::limiter) };
    const auto t = juce::Time::getMillisecondCounterHiRes(); bounce (p, 0, SR * 10); const double x = 10000 / (juce::Time::getMillisecondCounterHiRes() - t); std::cout << "    24 tracks, 100 effects: " << x << "x real time" << std::endl; CHECK (x > 3);
}
