#include "Helpers.h"
#include "core/Automation.h"

using namespace yosegi;
using namespace yosegi::test;

TEST ("an effect setting follows its curve in time, behind an effect with latency")
{
    const auto s = makeSource (SR * 2, 1, tone (1000, 0.25)); Project p; auto t = trackOf (s); t.effects = { makeEffect (FxType::denoise), makeEffect (FxType::gain) }; const auto lane = "fx:" + t.effects[1].id + ":gain"; lanePoints (t, lane) = { { 0, 0 }, { SR, -24 }, { SR * 2, -24 } }; const auto id = p.add (t).id;
    const auto a = bounce (p, 0, SR * 2); for (int k = 1; k < 9; ++k) { const int64 at = SR * k / 10; CHECK_NEAR (a.toneDb (1000, at - 480, at + 480), gainToDb (0.25) - 2.4 * k, 0.25); } CHECK_NEAR (a.toneDb (1000, SR * 3 / 2, SR * 2 - 2400), gainToDb (0.25) - 24, 0.05);
    const auto back = projectFrom (juce::JSON::parse (juce::JSON::toString (toVar (p)))); CHECK (automated (*back.track (id), lane)); auto* e = p.edit (id); e->effects.pop_back(); tidyLanes (p, *e); CHECK (e->lanes.empty());
}
TEST ("mute curves switch at their point, and send curves move only the send")
{
    const auto s = makeSource (SR * 2, 1, tone (1000, 0.25)); Project p; const auto bus = p.add (makeTrack ("bus", 0, Track::Kind::bus)).id; auto t = trackOf (s); t.effects = { makeEffect (FxType::limiter, { { "ceiling", 0 } }) }; lanePoints (t, "mute") = { { 0, 0 }, { SR, 1 } }; const auto id = p.add (t).id;
    const auto a = bounce (p, 0, SR * 2); CHECK_NEAR (a.level (4800, SR - 480), gainToDb (0.25 / std::sqrt (2.0)), 0.05); CHECK (a.level (SR + 9600, 2 * SR) < -120); CHECK (a.level (SR - 480, SR - 48) > -20);
    auto* e = p.edit (id); e->lanes.clear(); e->sends = { { bus, 0, false } }; lanePoints (*e, "send:" + bus) = { { 0, -60 }, { SR, -60 }, { SR + 1, 0 } }; const auto b = bounce (p, 0, SR * 2); CHECK_NEAR (b.level (4800, SR - 480), gainToDb (0.25 / std::sqrt (2.0)), 0.05); CHECK_NEAR (b.level (SR + 2400, SR * 2), gainToDb (0.5 / std::sqrt (2.0)), 0.05);
}
TEST ("frequencies move evenly in octaves, and an EQ band can sweep")
{
    CHECK_NEAR (curveAt ({ { 0, 100 }, { 100, 400 } }, 50, false, true), 200, 1e-9); CHECK_NEAR (curveAt ({ { 0, 1 }, { 100, 3 } }, 99, true), 1, 1e-12);
    const auto s = makeSource (SR * 2, 1, tone (1000, 0.25)); Project p; auto t = trackOf (s); t.effects = { makeEffect (FxType::eq, {}, { makeBand (BandType::lowPass, 20000) }) }; const auto lane = "fx:" + t.effects[0].id + ":band0.freq"; lanePoints (t, lane) = { { 0, 16000 }, { SR * 2, 62.5 } }; p.add (t);
    const auto a = bounce (p, 0, SR * 2); CHECK_NEAR (a.toneDb (1000, SR / 4, SR / 2), gainToDb (0.25), 0.3); CHECK_NEAR (a.toneDb (1000, SR - 960, SR + 960), gainToDb (0.25) - 3, 1.2); CHECK (a.toneDb (1000, SR * 3 / 2, SR * 7 / 4) < gainToDb (0.25) - 35);
}
