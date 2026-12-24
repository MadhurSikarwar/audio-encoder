#include "Helpers.h"

using namespace yosegi;
using namespace yosegi::test;

namespace
{
/** A voice-like sound: harmonics under a fixed envelope, so that its character can be told from its pitch. */
Source voice (double hz, double secs = 2, double drift = 0)
{
    auto phase = std::make_shared<double> (0); auto value = std::make_shared<float> (0.f);
    return makeSource ((int64) (secs * SR), 1, [=] (int64 i, int) { const double f = hz * std::pow (2, drift * (double) i / SR / 12); *phase += f / SR; double s = 0; for (int h = 1; h * f < 6000; ++h) { const double q = h * f, env = std::exp (-std::pow ((q - 700) / 350, 2)) + 0.5 * std::exp (-std::pow ((q - 2600) / 500, 2)) + 0.25 * std::exp (-q / 400); s += env * std::sin (2 * pi * h * *phase); } return *value = (float) (s * 0.09); });
}
/** Period by autocorrelation, refined between samples. */
double pitchOf (const Audio& a, int64 from, int n = 8192)
{
    auto corr = [&] (int lag) { double s = 0, e = 0, f = 0; for (int i = 0; i < n; ++i) { const double x = a.at (from + i), y = a.at (from + i + lag); s += x * y; e += x * x; f += y * y; } return s / std::sqrt (e * f + 1e-20); }; int best = 60; double top = -1; for (int l = 60; l < 700; ++l) if (const double c = corr (l); c > top + 0.004) { top = c; best = l; }
    const double l = corr (best - 1), m = corr (best), r = corr (best + 1); return SR / (best + 0.5 * (l - r) / (l - 2 * m + r));
}
double cents (double a, double b) { return 1200 * std::log2 (a / b); }
double difference (const Audio& a, const Source& s, int64 from, int64 to) { const auto f = PcmFile::open (s); std::vector<float> x ((size_t) (to - from)), y (x); f->read (from, (int) x.size(), x.data(), y.data()); double e = 0, w = 0; for (int64 i = from; i < to; ++i) { const double d = a.at (i) - x[(size_t) (i - from)]; e += d * d; w += (double) x[(size_t) (i - from)] * x[(size_t) (i - from)]; } return 10 * std::log10 (e / w + 1e-20); }
} // namespace

TEST ("clicks disappear and the music around them stays as it was")
{
    auto music = [n = noise (0.004)] (int64 i, int c) { const double t = (double) i / SR; return (float) (0.3 * std::sin (2 * pi * 330 * t) + 0.15 * std::sin (2 * pi * 990 * t + 1) + 0.05 * std::sin (2 * pi * 2750 * t)) + n (i, c); }; const auto clean = makeSource (SR * 2, 1, music); juce::Random r (9); std::map<int64, float> hits; for (int k = 0; k < 40; ++k) { const int64 at = 5000 + k * 2100 + r.nextInt (500); const int len = 1 + r.nextInt (30); for (int i = 0; i < len; ++i) hits[at + i] = (r.nextFloat() - 0.5f) * 1.2f; }
    const auto f = PcmFile::open (clean); const auto damaged = makeSource (SR * 2, 1, [&] (int64 i, int) { float a, b; f->read (i, 1, &a, &b); return a + (hits.contains (i) ? hits.at (i) : 0.f); }); const auto a = through (makeEffect (FxType::declick), damaged), was = through (makeEffect (FxType::gain), damaged); const double before = difference (was, clean, 4800, SR * 2 - 4800), after = difference (a, clean, 4800, SR * 2 - 4800); CHECK (after < before - 22); CHECK (after < -28);
    CHECK (difference (through (makeEffect (FxType::declick), clean), clean, 4800, SR * 2 - 4800) < -60); // nothing is taken for a click in clean audio
}
TEST ("drum strokes are not taken for clicks")
{
    const auto drums = makeSource (SR * 2, 1, [n = noise (1, 7)] (int64 i, int c) { const double u = std::fmod ((double) i / SR, 0.25); return (float) (std::sin (2 * pi * 420 * u) * 0.4 * std::exp (-u * 14)) + n (i, c) * 0.25f * (float) std::exp (-u * 160); }); CHECK (difference (through (makeEffect (FxType::declick), drums), drums, 4800, SR * 2 - 4800) < -30);
}
TEST ("clipped peaks are rebuilt")
{
    auto music = [] (int64 i, int) { const double t = (double) i / SR; return (float) (0.9 * std::sin (2 * pi * 220 * t) + 0.45 * std::sin (2 * pi * 550 * t + 0.5) + 0.2 * std::sin (2 * pi * 1430 * t)); }; const auto clean = makeSource (SR * 2, 1, music), cut = makeSource (SR * 2, 1, [music] (int64 i, int c) { return juce::jlimit (-0.8f, 0.8f, music (i, c)); });
    const auto a = through (makeEffect (FxType::declip, { { "output", 0 } }), cut), was = through (makeEffect (FxType::gain), cut); const double before = difference (was, clean, 9600, SR * 2 - 9600), after = difference (a, clean, 9600, SR * 2 - 9600); CHECK (after < before - 15); CHECK (difference (through (makeEffect (FxType::declip, { { "output", 0 } }), clean), clean, 9600, SR * 2 - 9600) < -40);
}
TEST ("pitch correction reaches the note and keeps the voice's character")
{
    for (double off : { -45.0, -20.0, 35.0 })
    {
        const double sung = 220 * std::pow (2, off / 1200); const auto a = through (makeEffect (FxType::pitch, { { "speed", 0 } }), voice (sung)); for (double t : { 0.5, 1.0, 1.5 }) CHECK_NEAR (cents (pitchOf (a, (int64) (t * SR)), 220), 0, 4);
        const auto truth = through (makeEffect (FxType::gain), voice (220)); const double got = pitchOf (a, SR); for (int h : { 1, 3, 4, 8, 12 }) { const double x = a.toneDb (h * got, SR, SR + 4800), y = truth.toneDb (h * 220, SR, SR + 4800); if (y > -45) CHECK_NEAR (x, y, 2.5); }
    }
}
TEST ("pitch correction follows the scale, the amount and the glide")
{
    // A slightly sharp C# in C major has to become D or C, never C#.
    const double sharp = 277.18 * std::pow (2, 20 / 1200.0); const auto a = through (makeEffect (FxType::pitch, { { "speed", 0 }, { "scale", 1 } }), voice (sharp)); CHECK_NEAR (cents (pitchOf (a, SR), 293.66), 0, 5);
    const auto half = through (makeEffect (FxType::pitch, { { "speed", 0 }, { "amount", 50 } }), voice (220 * std::pow (2, 40 / 1200.0))); CHECK_NEAR (cents (pitchOf (half, SR), 220), 20, 4);
    const auto s = voice (233); { const double d = difference (through (makeEffect (FxType::pitch, { { "amount", 0 } }), s), s, SR / 4, SR * 7 / 4); CHECK (d < -45); } const auto hiss = makeSource (SR, 1, noise()); CHECK (difference (through (makeEffect (FxType::pitch), hiss), hiss, 9600, SR - 9600) < -60); // no pitch, no change
}
