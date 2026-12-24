#include "Helpers.h"
#include "core/Filters.h"

using namespace yosegi;
using namespace yosegi::test;

static String ffmpeg (const juce::StringArray& args) { juce::ChildProcess c; juce::StringArray a { "ffmpeg", "-hide_banner", "-nostdin" }; a.addArray (args); return c.start (a) ? c.readAllProcessOutput() : String(); }
static juce::File save (const Audio& a) { static int n = 0; const auto f = tempDir().getChildFile ("out" + String (n++) + ".f32"); PcmWriter w (f); w.write (a.x.data(), (int64) a.x.size()); w.finish(); return f; }

TEST ("EQ bands match their drawn curve at every type")
{
    for (int t = 0; t <= (int) BandType::notch; ++t)
    {
        const auto type = (BandType) t; const auto e = makeEffect (FxType::eq, {}, { makeBand (type, 1000, 9) });
        for (double hz : { 120.0, 700.0, 1300.0, 9000.0 }) { const auto a = through (e, makeSource (SR, 1, tone (hz, 0.1))); const double want = responseDb (designBand (e.bands[0], SR), hz, SR); if (want > -70) CHECK_NEAR (a.toneDb (hz, SR / 2, SR) + 20, want, 0.03); }
    }
    const auto lp = makeBand (BandType::lowPass, 1000); CHECK_NEAR (responseDb (designBand (lp, SR), 1000, SR), -3.01, 0.02); CHECK_NEAR (responseDb (designBand (lp, SR), 4000, SR), -48.5, 1.5);
    const auto bp = makeBand (BandType::bandPass, 1000, 0, 2); CHECK_NEAR (responseDb (designBand (bp, SR), 1000, SR), 0, 0.05); CHECK_NEAR (responseDb (designBand (bp, SR), 1000 * std::pow (2, std::asinh (0.25) / std::log (2.0)), SR), -3.01, 0.05);
}
TEST ("loudness agrees with FFmpeg's EBU R128 meter")
{
    const auto s = makeSource (SR * 8, 2, [f = noise (0.5)] (int64 i, int c) { return f (i, c) * (float) (0.15 + 0.8 * std::pow (std::sin ((double) i / SR * 0.9), 4)) * (c ? 0.6f : 1.f); }); Project p; auto t = trackOf (s); t.effects = { makeEffect (FxType::eq, {}, { makeBand (BandType::lowPass, 9000) }) }; p.add (t); const auto a = bounce (p, 0, s.frames);
    const auto o = ffmpeg ({ "-f", "f32le", "-ar", "48000", "-ac", "2", "-i", save (a).getFullPathName(), "-af", "ebur128=peak=true", "-f", "null", "-" }), sum = o.fromLastOccurrenceOf ("Summary", false, false); CHECK (sum.isNotEmpty());
    CHECK_NEAR (a.report.integrated, sum.fromFirstOccurrenceOf ("I:", false, false).getDoubleValue(), 0.1); CHECK_NEAR (a.report.range, sum.fromFirstOccurrenceOf ("LRA:", false, false).getDoubleValue(), 0.3); CHECK_NEAR (a.report.truePeakDb, sum.fromFirstOccurrenceOf ("Peak:", false, false).getDoubleValue(), 0.15);
}
TEST ("the limiter never passes its ceiling, even between samples")
{
    const auto a = through (makeEffect (FxType::limiter, { { "gain", 18 }, { "ceiling", -1 } }), makeSource (SR * 3, 2, [f = noise (0.6)] (int64 i, int c) { return f (i, c) * (float) (i % 7000 < 200 ? 1 : 0.2) + 0.3f * (float) std::sin ((double) i * 1.3 + c); })); CHECK (a.report.samplePeakDb <= -0.999); CHECK (a.report.truePeakDb <= -0.7); CHECK (a.report.integrated > -12);
}
TEST ("the compressor follows its static curve")
{
    for (double in : { -30.0, -20.0, -8.0 }) { const auto a = through (makeEffect (FxType::compressor, { { "threshold", -20 }, { "ratio", 4 }, { "knee", 0 }, { "attack", 0.1 }, { "release", 2000 } }), makeSource (SR * 2, 1, tone (997, dbToGain (in)))); CHECK_NEAR (a.toneDb (997, SR, SR * 2), in <= -20 ? in : -20 + (in + 20) / 4, 0.25); }
    // A detector low cut keeps bass from pulling the level down.
    const auto s = makeSource (SR, 1, tone (50, 0.5)); CHECK (through (makeEffect (FxType::compressor, { { "threshold", -30 }, { "lowcut", 400 } }), s).toneDb (50, SR / 2, SR) > -7);
}
TEST ("multiband at rest has a flat response, and compresses one band only")
{
    const auto flat = makeEffect (FxType::multiband, { { "tl", 0 }, { "tm", 0 }, { "th", 0 } }); for (double hz : { 40.0, 160.0, 800.0, 3500.0, 12000.0 }) CHECK_NEAR (through (flat, makeSource (SR, 1, tone (hz, 0.1))).toneDb (hz, SR / 2, SR), -20, 0.05);
    const auto a = through (makeEffect (FxType::multiband, { { "tl", -40 }, { "tm", 0 }, { "th", 0 }, { "ratio", 10 } }), makeSource (SR, 1, [] (int64 i, int) { return (float) (0.25 * std::sin (2 * pi * 50 * (double) i / SR) + 0.1 * std::sin (2 * pi * 1000 * (double) i / SR)); })); CHECK (a.toneDb (50, SR / 2, SR) < -30); CHECK_NEAR (a.toneDb (1000, SR / 2, SR), -20, 0.2);
}
TEST ("the de-esser lowers loud high sounds and leaves the rest")
{
    const auto fx = makeEffect (FxType::deesser, { { "threshold", -40 }, { "range", 10 } }); CHECK_NEAR (through (fx, makeSource (SR, 1, tone (300, 0.3))).toneDb (300, SR / 2, SR), gainToDb (0.3), 0.1); CHECK_NEAR (through (fx, makeSource (SR, 1, tone (6000, 0.3))).toneDb (6000, SR / 2, SR), gainToDb (0.3) - 10, 0.6); CHECK_NEAR (through (fx, makeSource (SR, 1, tone (6000, 0.002))).toneDb (6000, SR / 2, SR), gainToDb (0.002), 0.1);
}
TEST ("saturation adds harmonics without audible aliasing")
{
    const auto a = through (makeEffect (FxType::saturation, { { "drive", 18 }, { "colour", 2 } }), makeSource (SR, 1, tone (7001, 0.5))); const double base = a.toneDb (7001, SR / 2, SR); CHECK (a.toneDb (21003, SR / 2, SR) > base - 40); for (double alias : { 48000 - 5 * 7001.0, 7 * 7001 - 48000.0, 9 * 7001.0 - 48000 }) CHECK (a.toneDb (std::abs (alias), SR / 2, SR) < base - 60);
    CHECK_NEAR (through (makeEffect (FxType::saturation, { { "drive", 0 } }), makeSource (SR, 1, tone (1000, 0.01))).toneDb (1000, SR / 2, SR), -40, 0.1); const auto tube = through (makeEffect (FxType::saturation, { { "drive", 12 }, { "colour", 1 } }), makeSource (SR, 1, tone (500, 0.4))); CHECK (tube.toneDb (1000, SR / 2, SR) > tube.toneDb (500, SR / 2, SR) - 35);
}
TEST ("delay repeats at the set time and fades by its feedback")
{
    const auto a = through (makeEffect (FxType::delay, { { "time", 100 }, { "feedback", 50 }, { "mix", 50 }, { "lowcut", 20 }, { "highcut", 20000 } }), makeSource (SR, 1, [] (int64 i, int) { return i >= 1000 && i < 1100 ? (float) (0.25 - 0.25 * std::cos (2 * pi * (double) (i - 1000) / 100)) : 0.f; })); auto top = [&] (int64 at) { float m = 0; for (int64 i = at; i < at + 120; ++i) m = std::max (m, std::abs (a.at (i))); return m; };
    CHECK_NEAR (top (1000), 0.5, 0.01); CHECK_NEAR (top (5800), 0.5, 0.06); CHECK_NEAR (top (10600) / top (5800), 0.5, 0.07); CHECK (top (3500) < 0.02f);
}
TEST ("reverb decays by 60 dB in the set time")
{
    const auto a = through (makeEffect (FxType::reverb, { { "mix", 100 }, { "decay", 1 }, { "damping", 20000 }, { "predelay", 0 } }), makeSource (SR * 2, 2, [f = noise (0.5)] (int64 i, int c) { return i < SR / 10 ? f (i, c) : 0.f; })); const double x = a.level (SR / 5, SR / 5 + 4800), y = a.level (SR / 5 + SR / 2, SR / 5 + SR / 2 + 4800); CHECK_NEAR (x - y, 30, 4); CHECK (std::abs (a.level (SR / 5, SR, 0) - a.level (SR / 5, SR, 1)) < 1.5);
}
TEST ("gate, hum and noise reduction clean up without hurting the signal")
{
    const auto g = through (makeEffect (FxType::gate, { { "threshold", -30 }, { "range", -60 }, { "hold", 10 }, { "release", 20 } }), makeSource (SR * 2, 1, [] (int64 i, int) { return (float) (std::sin (2 * pi * 400 * (double) i / SR) * (i < SR ? 0.3 : 0.003)); })); CHECK_NEAR (g.level (SR / 2, SR), gainToDb (0.3 / std::sqrt (2.0)), 0.1); CHECK (g.level (SR * 3 / 2, SR * 2) < -100);
    const auto h = through (makeEffect (FxType::hum), makeSource (SR * 4, 1, [] (int64 i, int) { const double t = (double) i / SR; return (float) (0.1 * std::sin (2 * pi * 50 * t) + 0.05 * std::sin (2 * pi * 150 * t) + 0.2 * std::sin (2 * pi * 440 * t)); })); CHECK (h.toneDb (50, SR * 2, SR * 4) < -54); CHECK (h.toneDb (150, SR * 2, SR * 4) < -60); CHECK_NEAR (h.toneDb (440, SR * 2, SR * 4), gainToDb (0.2), 0.05);
    const auto s = makeSource (SR * 3, 1, [f = noise (0.02)] (int64 i, int c) { return f (i, c) + (i > SR && i < SR * 2 ? 0.3f * (float) std::sin (2 * pi * 800 * (double) i / SR) : 0.f); }); std::vector<float> x (SR); const auto m = PcmFile::open (s); std::vector<float> y (SR); m->read (0, SR, x.data(), y.data()); auto e = makeEffect (FxType::denoise); e.noise = std::make_shared<const std::vector<float>> (learnNoise (x.data(), y.data(), SR, false));
    const auto d = through (e, s); CHECK (d.level (SR / 4, SR * 3 / 4) < gainToDb (0.02 / std::sqrt (3.0)) - 11); CHECK_NEAR (d.toneDb (800, SR * 5 / 4, SR * 7 / 4), gainToDb (0.3), 0.3);
}
TEST ("saved settings come back identical")
{
    Project p; p.name = "Mix \"one\""; const auto bus = p.add (makeTrack ("Verb", 1, Track::Kind::bus)).id; auto t = makeTrack ("Voice", 0); t.sends = { { bus, -9.5, true } }; t.effects = factoryPresets()[0].effects; t.effects[0].noise = std::make_shared<const std::vector<float>> (std::vector<float> { -80.5f, -90.25f }); t.volume = { { 5, -3 }, { 9, 1.5 } }; Clip c; c.id = "c"; c.start = 1LL << 40; c.length = 77; c.fadeIn = 7; c.reversed = true; c.edits = { { "e", 1, 2, 100.5, 200.25, -96, 4096 } }; t.clips = { c }; p.add (t); p.edit ("master")->effects = factoryPresets()[15].effects; p.markers = { { "m", "Verse", 99, Marker::Kind::sync } }; p.exporting.tags["artist"] = "Zoë";
    const auto text = juce::JSON::toString (toVar (p)); const auto q = projectFrom (juce::JSON::parse (text)); CHECK (juce::JSON::toString (toVar (q)) == text); CHECK (q.tracks[1]->clips[0].start == 1LL << 40); CHECK (q.tracks[1]->effects[1].get ("ratio") == 3); bool threw = false; try { projectFrom (juce::JSON::parse ("{\"a\":1}")); } catch (const std::exception&) { threw = true; } CHECK (threw);
}
TEST ("a damaged file with circular routing still opens")
{
    Project p; auto a = makeTrack ("a", 0, Track::Kind::bus), b = makeTrack ("b", 1, Track::Kind::bus); a.output = b.id; b.output = a.id; p.add (a); p.add (b); const auto q = projectFrom (juce::JSON::parse (juce::JSON::toString (toVar (p)))); CHECK (q.tracks[0]->output.isEmpty() != q.tracks[1]->output.isEmpty()); bounce (q, 0, 1000);
}
TEST ("an EQ band can work on the middle, the sides or one channel alone")
{
    const auto both = makeSource (SR, 2, tone (1000, 0.1)), apart = makeSource (SR, 2, [] (int64 i, int c) { return (c ? -1.f : 1.f) * 0.1f * (float) std::sin (2 * pi * 1000 * (double) i / SR); }); auto band = [] (int channel) { auto b = makeBand (BandType::bell, 1000, 6); b.channel = channel; return makeEffect (FxType::eq, {}, { b }); }; auto level = [] (const Effect& e, const Source& s, int c) { return through (e, s).toneDb (1000, SR / 2, SR, c) + 20; };
    CHECK_NEAR (level (band (1), both, 0), 6, 0.05); CHECK_NEAR (level (band (1), apart, 0), 0, 0.01); CHECK_NEAR (level (band (2), both, 1), 0, 0.01); CHECK_NEAR (level (band (2), apart, 1), 6, 0.05); CHECK_NEAR (level (band (3), both, 0), 6, 0.05); CHECK_NEAR (level (band (3), both, 1), 0, 0.01); CHECK_NEAR (level (band (4), both, 1), 6, 0.05);
}
TEST ("a dynamic EQ band moves only while its own range is loud")
{
    auto make = [] (double move) { auto b = makeBand (BandType::bell, 3000, 0, 2); b.move = move; b.threshold = -30; return makeEffect (FxType::eq, {}, { b }); };
    for (auto [in, want] : { std::pair { -40.0, 0.0 }, { -26.0, -3.0 }, { -10.0, -6.0 } }) CHECK_NEAR (through (make (-6), makeSource (SR, 1, tone (3000, dbToGain (in)))).toneDb (3000, SR / 2, SR) - in, want, 0.35);
    CHECK_NEAR (through (make (6), makeSource (SR, 1, tone (3000, 0.3))).toneDb (3000, SR / 2, SR) - gainToDb (0.3), 6, 0.1); CHECK_NEAR (through (make (-6), makeSource (SR, 1, tone (200, 0.7))).toneDb (200, SR / 2, SR) - gainToDb (0.7), 0, 0.1); // loud bass does not move a band at 3 kHz
    // It opens again after the loud moment.
    const auto a = through (make (-12), makeSource (SR * 2, 1, [] (int64 i, int) { return (i < SR ? 0.5f : 0.01f) * (float) std::sin (2 * pi * 3000 * (double) i / SR); })); CHECK_NEAR (a.toneDb (3000, SR * 7 / 4, SR * 2), -40, 0.2);
}
