#include "Helpers.h"
#include "core/Inspect.h"

using namespace yosegi;
using namespace yosegi::test;
using juce::File;

namespace
{
File folder() { static const auto d = [] { auto f = tempDir().getChildFile ("inspect"); f.createDirectory(); return f; }(); return d; }
/** Writes sound to a file of the given kind, with more arguments for FFmpeg where needed. */
File fileOf (const String& name, const Source& s, const juce::StringArray& codec = { "-c:a", "pcm_s24le" }) { const auto f = folder().getChildFile (name); juce::StringArray a { toolPath ("ffmpeg"), "-v", "error", "-y", "-f", "f32le", "-ar", String (SR), "-ac", String (s.channels), "-i", s.path }; a.addArray (codec); a.add (f.getFullPathName()); runTool (a, {}); return f; }
float music (int64 i, int c) { const double t = (double) i / SR; return (float) (0.55 * std::sin (2 * pi * 220 * t + c) + 0.27 * std::sin (2 * pi * 550 * t + 0.5) + 0.12 * std::sin (2 * pi * 1430 * t)); }
bool has (const std::vector<Finding>& v, Finding::Kind k) { return std::any_of (v.begin(), v.end(), [k] (auto& f) { return f.kind == k; }); }
const Finding& the (const std::vector<Finding>& v, Finding::Kind k) { for (auto& f : v) if (f.kind == k) return f; throw std::runtime_error ("a finding is missing"); }
String kinds (const std::vector<Finding>& v) { String s; for (auto& f : v) s << f.title << "; "; return s; }
void that (bool ok, const char* what, const String& info, int line) { yosegi::test::check (ok, what, __FILE__, line, info.toStdString()); }
std::map<int64, float> hits() { juce::Random r (9); std::map<int64, float> h; for (int k = 0; k < 40; ++k) { const int64 at = 5000 + k * 4100 + r.nextInt (500); const int len = 1 + r.nextInt (30); for (int i = 0; i < len; ++i) h[at + i] = (r.nextFloat() - 0.5f) * 1.2f; } return h; }
}

TEST ("inspect: the figures are those of the file")
{
    // Silence at both ends, and a wave that is off centre by a known amount in one channel.
    const auto s = makeSource (SR * 10, 2, [] (int64 i, int c) { const double t = (double) i / SR; return (t < 1.4 || t >= 6.8 ? 0.f : music (i, c)); }); const auto f = fileOf ("ends.wav", s); const auto i = inspect (f, {}); CHECK (i.info.sampleRate == SR && i.info.channels == 2 && i.info.bitDepth == 24 && i.frames == SR * 10 && i.bytes == f.getSize()); CHECK_NEAR (i.seconds (i.start), 1.4, 0.011); CHECK_NEAR (i.seconds (i.end), 6.8, 0.011); CHECK (i.clipped == 0 && i.flat.empty() && ! i.twins); for (double o : i.offset) CHECK_NEAR (o, 0, 1e-4);
    const auto m = measureFile (f, {}); CHECK_NEAR (i.loudness.integrated, m.integrated, 1e-9); CHECK_NEAR (i.loudness.truePeakDb, m.truePeakDb, 1e-9); CHECK_NEAR (i.loudness.range, m.range, 1e-9);
    const auto r = judge (i, -0.1); that (r.size() == 2 && the (r, Finding::emptyStart).title == "1.4 s of silence at the start" && the (r, Finding::emptyEnd).title == "3.2 s of silence at the end", "only the silence is worth telling", kinds (r), __LINE__); CHECK (the (r, Finding::emptyEnd).places.front().second == SR * 10 && ! the (r, Finding::emptyStart).serious);
    const auto off = inspect (fileOf ("off.wav", makeSource (SR * 3, 2, [] (int64 k, int c) { return music (k, c) * 0.5f + (c ? 0.05f : 0.f); })), {}); CHECK_NEAR (off.offset[0], 0, 5e-4); CHECK_NEAR (off.offset[1], 0.05, 5e-4); CHECK (the (judge (off, -1), Finding::offset).serious);
    CHECK (judge (inspect (fileOf ("fine.flac", makeSource (SR * 3, 2, [] (int64 k, int c) { return music (k, c) * 0.5f; }), { "-c:a", "flac" }), {}), -1).empty());
}
TEST ("inspect: cut off peaks are found, and round ones are left in peace")
{
    for (auto* codec : { "pcm_s16le", "pcm_s24le" }) { int64 cut = 0; for (int64 k = SR; k < SR * 2; ++k) for (int c = 0; c < 2; ++c) cut += std::abs (music (k, c)) > 0.7f; const auto i = inspect (fileOf (String ("cut ") + codec + ".wav", makeSource (SR * 4, 2, [] (int64 k, int c) { return k >= SR && k < SR * 2 ? juce::jlimit (-0.7f, 0.7f, music (k, c)) : music (k, c) * 0.7f; }), { "-c:a", codec }), {}); that (i.clipped > cut * 0.9 && i.clipped < cut * 1.02, "they are counted", String (codec) + ": " + String (i.clipped) + " of " + String (cut), __LINE__); CHECK (! i.flat.empty() && i.flat.front().first >= SR - 10 && i.flat.back().second <= SR * 2 + 10); const auto r = judge (i, 0); CHECK (the (r, Finding::clipping).serious && r.front().kind == Finding::clipping); }
    // One side only, as with a wave that is off centre.
    CHECK (inspect (fileOf ("half.wav", makeSource (SR * 2, 1, [] (int64 k, int) { return std::min (0.6f, music (k, 0)); })), {}).clipped > 500);
    // A low note at full level is flat for several samples at its top in a 16-bit file.
    for (double hz : { 27.5, 41.2, 110.0, 997.0 }) { const auto i = inspect (fileOf ("low.wav", makeSource (SR * 3, 1, tone (hz, 0.95)), { "-c:a", "pcm_s16le" }), {}); that (i.clipped == 0, "a pure note is not clipped", String (hz) + " Hz: " + String (i.clipped), __LINE__); } CHECK (inspect (fileOf ("noise.wav", makeSource (SR * 3, 2, noise (0.9)), { "-c:a", "pcm_s16le" }), {}).clipped == 0);
}
TEST ("inspect: clicks are found where they are, and strokes are not taken for them")
{
    const auto h = hits(); auto clean = [n = noise (0.002)] (int64 i, int c) { return music (i, 0) * 0.5f + n (i, c); }; const auto bad = makeSource (SR * 4, 1, [&] (int64 i, int c) { return clean (i, c) + (h.contains (i) ? h.at (i) : 0.f); }); const auto found = findClicks (bad, SR, {}); int right = 0; for (auto& [a, b] : found) { bool near_ = false; for (auto& [at, v] : h) near_ |= at >= a - 8 && at <= b + 8; right += near_; } that (found.size() >= 32 && found.size() <= 44 && right == (int) found.size(), "forty clicks", String ((int) found.size()) + ", " + String (right) + " in the right place", __LINE__);
    CHECK (findClicks (makeSource (SR * 4, 1, clean), SR, {}).empty()); const auto drums = makeSource (SR * 4, 2, [n = noise (1, 7)] (int64 i, int c) { const double u = std::fmod ((double) i / SR, 0.25); return (float) (std::sin (2 * pi * 420 * u) * 0.4 * std::exp (-u * 14)) + n (i, c) * 0.25f * (float) std::exp (-u * 160); }); const auto none = findClicks (drums, SR, {}); that (none.empty(), "drums", String ((int) none.size()), __LINE__);
    auto i = inspect (fileOf ("clicks.wav", bad), {}); CHECK (! has (judge (i, -0.1), Finding::clicks)); i.clicks = found; CHECK (the (judge (i, -0.1), Finding::clicks).serious);
}
TEST ("inspect: what is said about channels and peaks")
{
    auto of = [n = 0] (int ch, const Fn& f) mutable { return inspect (fileOf ("ch" + String (n++) + ".wav", makeSource (SR * 3, ch, f)), {}); }; auto half = [] (int64 i, int c) { return music (i, c) * 0.5f; };
    const auto one = judge (of (2, [&] (int64 i, int c) { return c ? 0.f : half (i, 0); }), -1); CHECK (the (one, Finding::deadChannel).title == "The right channel is silent" && the (one, Finding::deadChannel).serious && ! has (one, Finding::twins)); const auto against = judge (of (2, [&] (int64 i, int c) { return half (i, 0) * (c ? -1.f : 1.f); }), -1); CHECK (the (against, Finding::opposed).serious); const auto same = judge (of (2, [&] (int64 i, int) { return half (i, 0); }), -1); that (same.size() == 1 && same[0].kind == Finding::twins && same[0].fix.isEmpty(), "the same on both sides", kinds (same), __LINE__); CHECK (judge (of (2, [] (int64, int) { return 0.f; }), -1).front().kind == Finding::silent);
    // The ceiling is a matter of taste, so it can change without looking at the file again.
    const auto i = of (1, tone (997, 0.89)); CHECK (! has (judge (i, -0.5), Finding::peaks)); const auto over = judge (i, -3); CHECK (the (over, Finding::peaks).serious == false && ! the (over, Finding::peaks).places.empty()); auto hot = i; hot.loudness.truePeakDb = 1.2; CHECK (the (judge (hot, -1), Finding::peaks).serious);
    // Files with more channels are looked at as well, but not repaired.
    const auto six = of (6, [&] (int64 k, int c) { return c == 3 ? 0.f : juce::jlimit (-0.2f, 0.2f, half (k, c)); }); const auto r = judge (six, -1); CHECK (six.offset.size() == 6 && six.clipped > 1000 && std::isfinite (six.loudness.integrated)); CHECK (the (r, Finding::clipping).fix.isEmpty() && ! the (r, Finding::deadChannel).serious);
}
TEST ("inspect: repairs do what they say, in a new file")
{
    const auto h = hits(); const auto dir = folder(); const auto s = makeSource (SR * 6, 2, [&] (int64 i, int c) { const double t = (double) i / SR; if (t < 1 || t >= 5) return 0.f; const float x = juce::jlimit (-0.6f, 0.6f, music (i, c) * (t < 3 ? 0.9f : 0.45f)); return x * 1.3f + (t > 3.2 && h.contains (i - (int64) (SR * 3.2)) ? h.at (i - (int64) (SR * 3.2)) * 0.5f : 0.f) + 0.03f; });
    const auto src = fileOf ("damaged.flac", s, { "-c:a", "flac", "-metadata", "title=Old tape", "-metadata", "artist=Me" }); const auto before = src.loadFileAsString().hashCode64(); auto i = inspect (src, {}); i.clicks = findClicks (i.sound, SR, {}); auto was = judge (i, -1); for (auto k : { Finding::clipping, Finding::clicks, Finding::offset }) that (has (was, k), "it is damaged", kinds (was), __LINE__);
    // Silence is only cut where there is some, and an offset would hide it.
    auto t = treatmentFor (i, -1); CHECK (! t.any()); for (auto k : { Finding::clipping, Finding::clicks, Finding::offset, Finding::peaks }) { choose (t, k, true); CHECK (chosen (t, k)); } const auto out = dir.getChildFile ("mended.flac"); const auto r = repair (i, t, out, false, {}); auto j = inspect (out, {}); j.clicks = findClicks (j.sound, SR, {}); const auto now = judge (j, -1); that (! has (now, Finding::clipping) && ! has (now, Finding::peaks) && ! has (now, Finding::offset), "the damage is gone", kinds (now), __LINE__); CHECK (j.clicks->size() * 4 < i.clicks->size()); CHECK (j.loudness.truePeakDb <= -1 && j.loudness.truePeakDb > -1.6 && j.frames == i.frames && j.info.bitDepth == 24); CHECK (r.loudness.has_value() && ! r.copied);
    // What is shown before saving is what comes out.
    { const auto p = treated (i, t, {}); CHECK (p.clipped == j.clipped && p.frames == j.frames); CHECK_NEAR (p.loudness.integrated, j.loudness.integrated, 0.02); CHECK_NEAR (p.loudness.truePeakDb, j.loudness.truePeakDb, 0.05); CHECK_NEAR (p.offset[0], j.offset[0], 1e-4); }
    const auto tags = probe (out).tags; CHECK (tags.at ("title") == "Old tape" && tags.at ("artist") == "Me"); CHECK (src.loadFileAsString().hashCode64() == before); bool refused = false; try { repair (i, t, src, true, {}); } catch (const std::exception&) { refused = true; } CHECK (refused && src.loadFileAsString().hashCode64() == before);
    // The same for one that was cut off on one side only, below the peaks of the other.
    { const auto k = inspect (fileOf ("one side.wav", makeSource (SR * 3, 1, [] (int64 q, int) { return std::min (0.5f, music (q, 0)); })), {}); auto u = treatmentFor (k, -1); choose (u, Finding::clipping, true); const auto m = inspect (repair (k, u, dir.getChildFile ("one side mended.wav"), false, {}).file, {}); that (k.clipped > 1000 && m.clipped < k.clipped / 20, "one side", String (k.clipped) + " to " + String (m.clipped), __LINE__); }
    // Rebuilt peaks are higher than full scale, and must not be cut off again when they are saved, whether or not a ceiling was asked for.
    { const auto k = inspect (fileOf ("full.wav", makeSource (SR * 3, 2, [] (int64 q, int c) { return juce::jlimit (-0.999f, 0.999f, music (q, c) * 1.7f); }), { "-c:a", "pcm_s16le" }), {}); auto u = treatmentFor (k, -1); choose (u, Finding::clipping, true); const auto m = inspect (repair (k, u, dir.getChildFile ("full mended.wav"), false, {}).file, {}); that (k.clipped > 5000 && m.clipped < k.clipped / 1000 && m.loudness.truePeakDb <= -1 && m.top[0] < 0.9, "there is room for them", String (k.clipped) + " to " + String (m.clipped) + ", peak " + String (m.loudness.truePeakDb, 2), __LINE__); }
    // Centring leaves silence alone.
    { const auto k = inspect (fileOf ("part off.wav", makeSource (SR * 6, 1, [] (int64 q, int) { return q < SR * 2 || q >= SR * 4 ? 0.f : music (q, 0) * 0.5f + 0.06f; })), {}); CHECK_NEAR (k.offset[0], 0.06, 0.002); auto u = treatmentFor (k, -1); choose (u, Finding::offset, true); const auto m = treated (k, u, {}); CHECK_NEAR (m.offset[0], 0, 0.002); CHECK_NEAR (m.seconds (m.start), 2, 0.011); CHECK (PcmFile::open (m.sound)->data()[SR] == 0); }
    // Rebuilt peaks are closer to what was there before they were cut.
    { const auto whole = makeSource (SR * 2, 1, [] (int64 k, int) { return music (k, 0); }), cut = makeSource (SR * 2, 1, [] (int64 k, int) { return juce::jlimit (-0.6f, 0.6f, music (k, 0)); }); Temps temp; Treatment p; p.clipping = true; p.ceiling = 20; const auto back = treat (cut, SR, p, false, temp, {}); CHECK (back.frames == SR * 2 && back.channels == 1); const auto a = PcmFile::open (whole), b = PcmFile::open (cut), c = PcmFile::open (back); double old = 0, mended = 0; for (int64 k = 9600; k < SR * 2 - 9600; ++k) { old += juce::square (b->data()[k] - a->data()[k]); mended += juce::square (c->data()[k] - a->data()[k]); } that (10 * std::log10 (mended / old) < -12, "closer to the original", String (10 * std::log10 (mended / old), 1) + " dB", __LINE__); }
}
TEST ("inspect: no repair makes a file clip")
{
    // The mean lies on one side and the higher peak on the other, so centring raises that peak.
    auto lean = [] (double size, double off) { return [=] (int64 i, int) { const double p = 2 * pi * 180 * (double) i / SR; return (float) ((off - size * (std::cos (p) + 0.5 * std::cos (2 * p) + 0.33 * std::cos (3 * p))) * std::min (1.0, (double) std::min (i, SR * 3 - 1 - i) / 960)); }; }; // a start or an end at full level would count as a peak itself
    const auto dir = folder();
    const auto i = inspect (fileOf ("lean.wav", makeSource (SR * 3, 2, lean (0.58, 0.18))), {}); CHECK (i.clipped == 0 && i.loudness.truePeakDb < -0.9); auto t = treatmentFor (i, -1); choose (t, Finding::offset, true); const auto r = repair (i, t, dir.getChildFile ("upright.wav"), false, {}); const auto m = inspect (r.file, {}); that (m.clipped == 0 && r.clipped == 0 && m.loudness.truePeakDb <= -1 + 0.05, "centred without damage", String (m.clipped) + " clipped, peak " + String (m.loudness.truePeakDb, 2), __LINE__); CHECK_NEAR (treated (i, t, {}).loudness.truePeakDb, m.loudness.truePeakDb, 0.05);
    // Nobody asked for a file that already is above the ceiling to be turned down, so other repairs keep its level.
    const auto hot = inspect (fileOf ("hot.wav", makeSource (SR * 5, 2, [] (int64 k, int) { return k < SR * 2 ? 0.f : 0.97f * (float) std::sin (2 * pi * 300 * (double) k / SR); })), {}); auto u = treatmentFor (hot, -1); choose (u, Finding::emptyStart, true); CHECK_NEAR (inspect (repair (hot, u, dir.getChildFile ("hot cut.wav"), false, {}).file, {}).loudness.truePeakDb, hot.loudness.truePeakDb, 0.05);
}
TEST ("inspect: a file that has changed is not repaired with old results")
{
    const auto dir = folder(); auto with = [] (double quiet) { return makeSource (SR * 3, 1, [=] (int64 i, int) { return i < quiet * SR ? 0.f : music (i, 0) * 0.5f; }); }; const auto f = fileOf ("moving.wav", with (1)); const auto i = inspect (f, {}); auto t = treatmentFor (i, -1); choose (t, Finding::emptyStart, true); const auto out = dir.getChildFile ("moved.wav"); auto why = [&] { try { repair (i, t, out, false, {}); } catch (const std::exception& e) { return String::fromUTF8 (e.what()); } return String(); };
    // Another recording of the same length, put there with the old date.
    const auto date = f.getLastModificationTime(); fileOf ("moving.wav", with (0)); f.setLastModificationTime (date); const auto said = why(); that (said.contains ("moving.wav has changed") && ! out.exists(), "it says so", said, __LINE__); fileOf ("moving.wav", with (1)); CHECK (why().isEmpty()); CHECK_NEAR (probe (out).info.duration, 2.05, 0.02); out.deleteFile(); f.deleteFile(); CHECK (why().contains ("not found") && ! out.exists());
}
TEST ("inspect: cutting silence, and putting channels right")
{
    CHECK (grouped (999) == "999" && grouped (1000) == "1,000" && grouped (1234567) == "1,234,567" && grouped (-1234) == "-1,234" && decibels (-0.04) == "0.0" && decibels (-1.25).startsWith ("-1."));
    const auto dir = folder(); const auto ends = inspect (fileOf ("trim.wav", makeSource (SR * 9, 2, [] (int64 i, int c) { const double t = (double) i / SR; return t < 2 || t >= 5 ? 0.f : music (i, c) * 0.5f; })), {}); auto t = treatmentFor (ends, -1); choose (t, Finding::emptyStart, true); choose (t, Finding::emptyEnd, true); const auto r = repair (ends, t, dir.getChildFile ("trimmed.wav"), false, {}); CHECK_NEAR (r.info.duration, 3.25, 0.03); const auto i = inspect (r.file, {}); CHECK (i.start > 0 && i.seconds (i.start) < 0.07); { Temps temp; CHECK (treat (ends.sound, SR, t, false, temp, {}).frames == SR * 9); } // for comparing, the length stays
    const auto one = inspect (fileOf ("left.wav", makeSource (SR * 2, 2, [] (int64 k, int c) { return c ? music (k, 0) * 0.5f : 0.f; })), {}); t = treatmentFor (one, -1); choose (t, Finding::deadChannel, true); CHECK (t.good == 1); const auto both = inspect (repair (one, t, dir.getChildFile ("both.wav"), false, {}).file, {}); CHECK (both.twins || std::abs (both.correlation - 1) < 1e-3); CHECK_NEAR (both.top[0], one.top[1], 1e-3);
    const auto against = inspect (fileOf ("against.wav", makeSource (SR * 2, 2, [] (int64 k, int c) { return music (k, 0) * (c ? -0.5f : 0.5f); })), {}); CHECK_NEAR (against.correlation, -1, 1e-3); t = treatmentFor (against, -1); choose (t, Finding::opposed, true); CHECK_NEAR (inspect (repair (against, t, dir.getChildFile ("together.wav"), false, {}).file, {}).correlation, 1, 1e-3);
    const auto files = Folders::temporary().findChildFiles (File::findFiles, false).size(); { const auto k = inspect (dir.getChildFile ("left.wav"), {}); CHECK (Folders::temporary().findChildFiles (File::findFiles, false).size() == files + 1); } CHECK (Folders::temporary().findChildFiles (File::findFiles, false).size() == files); // what was read goes when the report goes
}
