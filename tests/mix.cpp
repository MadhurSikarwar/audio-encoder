#include "Helpers.h"
#include "core/Encode.h"
#include "core/Player.h"

using namespace yosegi;
using namespace yosegi::test;

TEST ("clips land on the exact sample with offset, gain and channel layout")
{
    const auto s = makeSource (1000, 2, [] (int64 i, int c) { return (float) (i + 1) / 2000.f * (c ? -1.f : 1.f); }); Project p; auto t = trackOf (s, 333); t.clips[0].offset = 100; t.clips[0].length = 400; t.clips[0].gainDb = -6.0206; p.add (t); p.softCuts = false;
    const auto a = bounce (p, 0, 1000); CHECK (a.at (332) == 0.f); CHECK_NEAR (a.at (333), 101 / 4000.0, 1e-6); CHECK_NEAR (a.at (333, 1), -101 / 4000.0, 1e-6); CHECK_NEAR (a.at (732), 500 / 4000.0, 1e-6); CHECK (a.at (733) == 0.f);
}
TEST ("tracks sum linearly and mute and solo work")
{
    const auto s = makeSource (SR, 1, tone (440, 0.2)); Project p; p.add (trackOf (s)); p.add (trackOf (s)); CHECK_NEAR (bounce (p, 0, SR).level (4800, SR), gainToDb (0.4 / std::sqrt (2.0)), 0.01);
    p.edit (p.tracks[0]->id)->mute = true; CHECK_NEAR (bounce (p, 0, SR).level (4800, SR), gainToDb (0.2 / std::sqrt (2.0)), 0.01);
    p.edit (p.tracks[0]->id)->solo = true; CHECK (bounce (p, 0, SR).level (4800, SR) < -200);
}
TEST ("every effect reports its true latency and stays in time")
{
    const auto s = makeSource (SR, 1, [] (int64 i, int) { return i == 20000 ? 0.5f : 0.f; });
    for (auto& f : allSpecs())
    {
        if (f.type == FxType::synth || f.type == FxType::sampler || f.type == FxType::plugin || f.type == FxType::reverb || f.type == FxType::room || f.type == FxType::amp || f.type == FxType::delay || f.type == FxType::chorus || f.type == FxType::gate || f.type == FxType::declick) continue; // a single sample is a click
        const auto a = through (makeEffect (f.type), s); int64 at = 0; for (int64 i = 0; i < a.frames(); ++i) if (std::abs (a.at (i)) > std::abs (a.at (at))) at = i; yosegi::test::check (std::abs (at - 20000) <= 1, f.key, __FILE__, __LINE__, std::to_string (at));
    }
}
TEST ("tracks with different latency stay aligned, through a bus too")
{
    const auto s = makeSource (SR, 1, noise()), inv = makeSource (SR, 1, [f = noise()] (int64 i, int c) { return -f (i, c); }); Project p; auto& bus = p.add (makeTrack ("bus", 0, Track::Kind::bus)); bus.effects = { makeEffect (FxType::denoise) };
    auto a = trackOf (s); a.effects = { makeEffect (FxType::limiter, { { "ceiling", 0 } }) }; a.output = bus.id; p.add (a); p.add (trackOf (inv)); CHECK (bounce (p, 0, SR).level (4800, SR - 4800) < -90);
}
TEST ("sends add to a bus before or after the fader")
{
    const auto s = makeSource (SR, 1, tone (1000, 0.25)); Project p; const auto bus = p.add (makeTrack ("bus", 0, Track::Kind::bus)).id; auto t = trackOf (s); t.volumeDb = -120; t.sends = { { bus, -6.0206, true } }; const auto id = p.add (t).id;
    const double want = gainToDb (0.125 / std::sqrt (2.0)); CHECK_NEAR (bounce (p, 0, SR).level (4800, SR), want, 0.01); p.edit (id)->sends[0].preFader = false; CHECK (bounce (p, 0, SR).level (4800, SR) < -200); p.edit (id)->volumeDb = 0; p.edit (id)->sends[0].db = 0; CHECK_NEAR (bounce (p, 0, SR).level (4800, SR), gainToDb (0.5 / std::sqrt (2.0)), 0.01);
    CHECK (p.wouldLoop (bus, bus)); CHECK (! p.wouldLoop (id, bus));
    // Comparing with the original leaves the send out, since its bus would only add a second dry copy.
    CHECK_NEAR (bounce (p, 0, SR, "master", true).level (4800, SR), gainToDb (0.25 / std::sqrt (2.0)), 0.01);
}
TEST ("soloing a track keeps its bus and silences the rest")
{
    const auto s = makeSource (SR, 1, tone (1000, 0.25)), u = makeSource (SR, 1, tone (3000, 0.25)); Project p; const auto bus = p.add (makeTrack ("bus", 0, Track::Kind::bus)).id; auto a = trackOf (s); a.output = bus; a.solo = true; p.add (a); p.add (trackOf (u));
    const auto r = bounce (p, 0, SR); CHECK_NEAR (r.toneDb (1000, 4800, SR), gainToDb (0.25), 0.02); CHECK (r.toneDb (3000, 4800, SR) < -120);
}
TEST ("a sidechain ducks one track with another, and circles are ignored")
{
    const auto music = makeSource (SR, 1, tone (500, 0.25)), kick = makeSource (SR, 1, [] (int64 i, int) { return i > SR / 2 ? 0.8f * (float) std::sin (2 * pi * 60 * (double) i / SR) : 0.f; }); Project p; auto k = trackOf (kick); k.volumeDb = -60; auto m = trackOf (music); auto c = makeEffect (FxType::compressor, { { "threshold", -70 }, { "ratio", 20 }, { "attack", 1 } }); c.sidechain = k.id; m.effects = { c }; p.add (k); const auto id = p.add (m).id;
    const auto a = bounce (p, 0, SR); CHECK_NEAR (a.toneDb (500, 4800, SR / 2), gainToDb (0.25), 0.05); CHECK (a.toneDb (500, SR * 3 / 4, SR) < gainToDb (0.25) - 5); auto back = makeEffect (FxType::gate); back.sidechain = id; p.edit (k.id)->effects = { back }; bounce (p, 0, 4800);
}
TEST ("fades and automation follow their shapes")
{
    const auto s = makeSource (SR, 1, [] (int64, int) { return 0.5f; }); Project p; auto t = trackOf (s); t.clips[0].fadeIn = 10000; t.clips[0].curve = FadeCurve::linear; t.clips[0].fadeOut = 10000; t.volume = { { 20000, 0 }, { 30000, -20 } }; p.add (t);
    const auto a = bounce (p, 0, SR); CHECK_NEAR (a.at (5000), 0.25, 1e-3); CHECK_NEAR (a.at (15000), 0.5, 1e-4); CHECK_NEAR (gainToDb (a.at (25000) / 0.5), -10, 0.4); CHECK_NEAR (gainToDb (a.at (33000) / 0.5), -20, 0.05);
}
TEST ("bypass and original are exact copies of the input in time")
{
    const auto s = makeSource (SR, 2, noise()); for (auto& f : allSpecs())
    {
        if (f.type == FxType::plugin || f.type == FxType::synth || f.type == FxType::sampler) continue; // instruments have no original to compare with
        auto e = makeEffect (f.type); e.bypass = true; Project p; auto t = trackOf (s); t.effects = { e }; const auto id = p.add (t).id; const auto a = bounce (p, 0, SR); p.edit (id)->effects[0].bypass = false; const auto b = bounce (p, 0, SR, "master", true); Project d; d.add (trackOf (s)); const auto r = bounce (d, 0, SR);
        float worst = 0; for (size_t i = 0; i < r.x.size(); ++i) worst = std::max ({ worst, std::abs (a.x[i] - r.x[i]), std::abs (b.x[i] - r.x[i]) }); yosegi::test::check (worst < 1e-6f, f.key, __FILE__, __LINE__, std::to_string (worst));
    }
}
TEST ("rendering the middle matches the middle of a full render")
{
    const auto s = makeSource (SR * 4, 2, noise()); Project p; auto t = trackOf (s); t.effects = { makeEffect (FxType::eq, {}, { makeBand (BandType::bell, 200, 6) }), makeEffect (FxType::compressor) }; p.add (t); const auto all = bounce (p, 0, SR * 4), mid = bounce (p, SR * 3, SR * 3 + 9600); float w = 0; for (int64 i = 0; i < 9600; ++i) w = std::max (w, std::abs (all.at (SR * 3 + i) - mid.at (i))); CHECK (w < 1e-3f);
}
TEST ("normalising lands on the target without passing the ceiling")
{
    const auto s = makeSource (SR * 6, 2, [f = noise (0.2)] (int64 i, int c) { return f (i, c) * (float) (i % 12000 < 300 ? 4 : 0.6); }); Project p; p.add (trackOf (s)); Render r (p); const auto f = tempDir().getChildFile ("norm.f32"); const auto rep = bounceToFile (r, 0, s.frames, f, std::pair { -14.0, -1.0 });
    CHECK_NEAR (rep.integrated, -14, 0.2); CHECK (rep.truePeakDb <= -0.95); CHECK (f.getSize() == s.frames * 8);
}
TEST ("short sounds reach the loudness target as well")
{
    // Measured over exactly what is in the file, since silence counted on top would make it too loud.
    for (double secs : { 0.41, 0.7, 1.0, 3.0 }) for (bool mono : { false, true })
    {
        const auto s = makeSource ((int64) (SR * secs), 2, noise (0.1)); Project p; p.add (trackOf (s)); Render r (p); r.mono = mono; const auto f = tempDir().getChildFile ("short-" + newId() + ".f32"); const auto rep = bounceToFile (r, 0, s.frames, f, std::pair { -16.0, -1.0 }); const auto in = PcmFile::open ({ f.getFullPathName(), s.frames, 2 }); CHECK (in && f.getSize() == s.frames * 8); if (! in) continue;
        std::vector<float> L ((size_t) s.frames), R (L); in->read (0, (int) s.frames, L.data(), R.data()); if (mono) std::fill (R.begin(), R.end(), 0.f); LoudnessMeter m (SR); m.process (L.data(), R.data(), (int) s.frames); CHECK_NEAR (m.integrated(), -16, 0.15); CHECK_NEAR (rep.integrated, m.integrated(), 0.01);
        // FFmpeg has a meter of its own.
        const auto text = runTool ({ toolPath ("ffmpeg"), "-hide_banner", "-nostats", "-f", "f32le", "-ar", String (SR), "-ac", "2", "-i", f.getFullPathName(), "-af", mono ? "pan=mono|c0=c0,ebur128" : "ebur128", "-f", "null", "-" }, {}); CHECK_NEAR (text.fromLastOccurrenceOf ("I:", false, false).getDoubleValue(), -16, 0.2);
    }
}
TEST ("playback seeks, stops and loops without gaps or clicks")
{
    const auto s = makeSource (SR * 2, 1, tone (100, 0.5)); Project p; p.add (trackOf (s)); Engine e (SR); e.setProject (p); Player pl (e); std::vector<float> L (480), R (480), out; auto run = [&] (int blocks) { for (int i = 0; i < blocks; ++i) { pl.render (L.data(), R.data(), 480); out.insert (out.end(), L.begin(), L.end()); } };
    run (2); CHECK (pl.heard() == 0); pl.play(); run (20); CHECK (pl.heard() == 9600); pl.seek (48000); run (10); CHECK (pl.heard() > 48000 && pl.heard() <= 48000 + 4800); pl.setLoop (true, 4800, 9600); pl.seek (4800); run (50); CHECK (pl.heard() >= 4800 && pl.heard() <= 9600);
    pl.stop(); run (3); const auto where = pl.heard(); run (3); CHECK (pl.heard() == where); float jump = 0; for (size_t i = 1; i < out.size(); ++i) jump = std::max (jump, std::abs (out[i] - out[i - 1])); CHECK (jump < 0.012f); CHECK (out.back() == 0.f);
}
TEST ("edits during playback never drop the audio")
{
    const auto s = makeSource (SR * 2, 2, tone (200, 0.4)); Project p; const auto id = p.add (trackOf (s)).id; Engine e (SR); e.setProject (p); std::atomic<bool> done { false }; float low = 1; std::thread audio ([&] { float L[kBlock], R[kBlock]; e.reset(); for (int64 i = 0; ! done; i = (i + kBlock) % SR) { e.process (i, kBlock, L, R); float m = 0; for (int k = 0; k < kBlock; ++k) m = std::max (m, std::abs (L[k])); if (i > kBlock) low = std::min (low, m); } });
    for (int i = 0; i < 400; ++i) { auto* t = p.edit (id); if (i % 5 == 0) t->effects.push_back (makeEffect (FxType::eq)); if (t->effects.size() > 6) t->effects.erase (t->effects.begin()); t->pan = (i % 9 - 4) / 20.0; e.setProject (p); juce::Thread::sleep (1); } done = true; audio.join(); CHECK (low > 0.1f);
}
