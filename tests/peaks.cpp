#include "Helpers.h"
#include "core/Convert.h"
#include "core/Inspect.h"

using namespace yosegi;
using namespace yosegi::test;
using juce::File;

/** Peaks as they are in the finished file, not as they were on the way there. */
namespace
{
void that (bool ok, const String& what, const String& info, int line) { yosegi::test::check (ok, what.toRawUTF8(), __FILE__, line, info.toStdString()); }
File folder() { auto d = tempDir().getChildFile ("peaks"); d.createDirectory(); return d; }
File wavOf (const String& name, const Source& s, int rate = SR) { const auto f = folder().getChildFile (name); runTool ({ toolPath ("ffmpeg"), "-v", "error", "-y", "-f", "f32le", "-ar", String (rate), "-ac", String (s.channels), "-i", s.path, "-c:a", "pcm_f32le", f.getFullPathName() }, {}); return f; }
/** Integrated loudness and true peak, from a meter that is not ours. */
std::pair<double, double> heard (const File& f) { const auto t = runTool ({ toolPath ("ffmpeg"), "-hide_banner", "-nostdin", "-nostats", "-i", f.getFullPathName(), "-map", "0:a:0", "-af", "ebur128=peak=true:framelog=quiet", "-f", "null", "-" }, {}).fromLastOccurrenceOf ("Summary:", false, false); auto v = [&t] (const char* n) { return t.fromFirstOccurrenceOf (n, false, false).trimStart().getDoubleValue(); }; return { v ("I:"), v ("Peak:") }; }
/** A loud mix: a drum, a bass and a chord, pushed into each other as much as is usual. */
Source loud (double push) { juce::Random r (5); std::array<double, 2> low {}; return makeSource (SR * 12, 2, [=] (int64 i, int c) mutable { const double t = (double) i / SR, beat = std::fmod (t * 2, 1.0) / 2, n = r.nextDouble() * 2 - 1; auto& l = low[(size_t) c]; l += (n - l) * 0.25; double x = 0.8 * std::exp (-beat * 14) * std::sin (2 * pi * (55 * beat + 8 * (1 - std::exp (-beat * 40)))) + 0.7 * l * std::exp (-std::fmod (t * 4 + 0.5, 1.0) * 6); for (int k = 1; k <= 12; ++k) x += 0.16 / k * (std::sin (2 * pi * 110 * k * t) + std::sin (2 * pi * (c ? 164.9 : 164.7) * k * t + 1) + std::sin (2 * pi * 220.5 * k * t + 2)); return (float) std::tanh (push * x) * 0.9f; }); }
}

TEST ("peaks: a finished file keeps to its ceiling")
{
    const auto from = wavOf ("loud.wav", loud (1.2)), hard = wavOf ("hard.wav", makeSource (SR * 8, 2, [n = noise (0.9, 7)] (int64 i, int c) { return n (i, c) > 0 ? 0.8f : -0.8f; })); struct Way { const char* format; int kbps, rate; }; int lowered = 0; std::vector<Way> ways { { "wav", 0, 44100 }, { "mp3", 96, 48000 }, { "mp3", 320, 44100 }, { "aac", 96, 48000 }, { "opus", 96, 48000 } }; std::vector<std::thread> all; std::vector<Converted> got (ways.size());
    for (size_t i = 0; i < ways.size(); ++i) all.emplace_back ([&, i] { ConvertSettings c; c.sound.format = ways[i].format; c.sound.bitrate = ways[i].kbps; c.sound.sampleRate = ways[i].rate; c.sound.bitDepth = 24; c.sound.normalise = true; c.sound.lufs = -9; c.sound.ceiling = -1; try { got[i] = convert (from, c, folder().getChildFile ("out" + String ((int) i) + "." + format (ways[i].format).ext), true, {}); } catch (const std::exception& e) { got[i].note = e.what(); } }); for (auto& t : all) t.join();
    for (size_t i = 0; i < ways.size(); ++i) { const auto& g = got[i]; const auto info = String (ways[i].format) + " " + String (ways[i].kbps) + ", " + g.note; if (! g.loudness) { that (false, "converted", info, __LINE__); continue; } const auto [l, p] = heard (g.file); lowered += g.note.contains ("limiter") || g.note.contains ("quieter"); that (g.loudness->truePeakDb <= -0.94 && p <= -0.85, "the ceiling", info + ": " + String (g.loudness->truePeakDb, 2) + " and " + String (p, 1) + " dBTP", __LINE__); that (std::abs (l + 9) < 0.7 && std::abs (g.loudness->integrated + 9) < 0.7 /* encoders leave out the highest tones, which count for something */, "the loudness", info + ": " + String (l, 1), __LINE__); }
    printf ("     %d of 5 had to be made again\n", lowered); that (lowered >= 2, "encoders do bring peaks back", String (lowered) + " of 5", __LINE__); CHECK (folder().findChildFiles (File::findFiles, false, "*.new.*").isEmpty());
    // Nothing but edges: a limiter cannot win here, so the ceiling is kept by turning down, and that is said.
    { ConvertSettings c; c.sound.format = "opus"; c.sound.bitrate = 64; c.sound.normalise = true; c.sound.lufs = -8; c.sound.ceiling = -1; const auto g = convert (hard, c, folder().getChildFile ("hard.opus"), true, {}); that (g.loudness && g.loudness->truePeakDb < -0.8 && g.note.contains ("quieter"), "edges", g.note + " " + String (g.loudness ? g.loudness->truePeakDb : 0, 2), __LINE__); }
    // Nobody asked for a loudness here, so nothing is changed.
    ConvertSettings c; c.sound.format = "mp3"; c.sound.bitrate = 128; const auto g = convert (from, c, folder().getChildFile ("plain.mp3"), true, {}); const double was = heard (from).first; that (g.loudness && std::abs (g.loudness->integrated - was) < 0.7 && g.note.isEmpty(), "left as it was", String (was, 1) + " and " + String (g.loudness ? g.loudness->integrated : 0, 1) + " LUFS, " + g.note, __LINE__);
}
TEST ("peaks: it is tried a few times and then said")
{
    const auto f = wavOf ("over.wav", makeSource (SR * 2, 2, tone (997, 0.99))); std::vector<double> asked; std::vector<double> downs; auto r = underCeiling (-3, [&] (double c, double, const Job&) { asked.push_back (c); Encoded e; e.file = f; return e; }, {}); CHECK (asked.size() == 4 && asked[0] == -3 && asked[1] < -5.5 && asked[3] < asked[2]); CHECK (r.over && r.note (-3).contains ("above the ceiling")); asked.clear(); r = underCeiling (0, [&] (double c, double, const Job&) { asked.push_back (c); Encoded e; e.file = f; return e; }, {}); CHECK (asked.size() == 1 && ! r.over && ! r.lowered && r.note (0).isEmpty() && r.loudness);
    bool stopped = false; try { underCeiling (-3, [&] (double, double, const Job& j) { j.check(); Encoded e; e.file = f; return e; }, { {}, [] { return true; } }); } catch (const Cancelled&) { stopped = true; } CHECK (stopped);
}
TEST ("peaks: a recording that ends while it is cut off")
{
    auto quiet = [] (int64 i) { return 0.3f * (float) std::sin ((double) i * 0.05); }; auto look = [] (const char* n, const Source& s) { return inspect (wavOf (n, s), {}); }; const int64 n = SR;
    { const auto r = look ("end.wav", makeSource (n, 1, [=] (int64 i, int) { return i >= n - 10 ? 1.f : quiet (i); })); that (r.flat.size() == 1 && r.flat[0] == Stretch { n - 10, n } && r.clipped == 10, "at the end", String ((int) r.flat.size()) + ", " + String (r.clipped), __LINE__); }
    { const auto r = look ("right.wav", makeSource (n, 2, [=] (int64 i, int c) { return c && i >= n - 6 ? -0.9f : quiet (i); })); CHECK (r.flat.size() == 1 && r.clipped == 6); } { const auto r = look ("whole.wav", makeSource (n, 1, [] (int64, int) { return 0.8f; })); CHECK (r.frames == n); }
    // One that ends on the round top of a low note was not cut off.
    { const double w = 2 * pi * 20 / SR; const auto r = look ("round.wav", makeSource (n, 1, [=] (int64 i, int) { return (float) (0.8 * std::cos ((double) (n - 1 - i) * w)); })); that (r.flat.empty() && r.clipped == 0, "a round top", String (r.clipped), __LINE__); }
}
