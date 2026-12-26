#include "Loudness.h"

namespace yosegi
{
static double toLufs (double e) { return e > 0 ? -0.691 + 10 * std::log10 (e) : -INFINITY; }
static double fromLufs (double l) { return std::pow (10.0, (l + 0.691) / 10); }

LoudnessMeter::LoudnessMeter (double sr) : hop (juce::roundToInt (sr * 0.1))
{
    double K = std::tan (pi * 1681.974450955533 / sr), Q = 0.7071752369554196;
    const double Vh = std::pow (10, 3.999843853973347 / 20), Vb = std::pow (Vh, 0.4996667741545416);
    double a = 1 + K / Q + K * K;
    const double s[] { (Vh + Vb * K / Q + K * K) / a, 2 * (K * K - Vh) / a, (Vh - Vb * K / Q + K * K) / a, 2 * (K * K - 1) / a, (1 - K / Q + K * K) / a };
    shelf.set (s);
    K = std::tan (pi * 38.13547087602444 / sr); Q = 0.5003270373238773; a = 1 + K / Q + K * K;
    const double h[] { 1, -2, 1, 2 * (K * K - 1) / a, (1 - K / Q + K * K) / a };
    highpass.set (h);
}

void LoudnessMeter::reset()
{
    shelf.reset(); highpass.reset(); tl.reset(); tr.reset(); ring.fill (0); acc = 0; count = 0; hops = 0; blocks.clear(); shorts.clear();
    momentary = shortTerm = -INFINITY; truePeak = samplePeak = 0; clipped = 0;
}

void LoudnessMeter::process (const float* L, const float* R, int n)
{
    if (restart.load (std::memory_order_relaxed) && restart.exchange (false)) reset();
    double tp = truePeak, sp = samplePeak; int64 over = 0;
    for (int i = 0; i < n; ++i)
    {
        const double s = std::max (std::abs (L[i]), std::abs (R[i]));
        sp = std::max (sp, s); over += s > 1; tp = std::max (tp, std::max (tl.tick (L[i]), tr.tick (R[i])));
        const double l = highpass.left (shelf.left (L[i])), r = highpass.right (shelf.right (R[i]));
        acc += l * l + r * r;
        if (++count == hop) endHop();
    }
    truePeak = tp; samplePeak = sp; if (over) clipped += over;
}

void LoudnessMeter::endHop()
{
    ring[(size_t) (hops++ % 30)] = acc / hop; acc = 0; count = 0;
    auto mean = [this] (int k) { double s = 0; for (int i = 1; i <= k; ++i) s += ring[(size_t) ((hops - i + 30) % 30)]; return toLufs (s / k); };
    if (hops >= 4) { momentary = mean (4); blocks.add (momentary); }
    if (hops >= 30) { shortTerm = mean (30); shorts.add (shortTerm); }
}

double LoudnessMeter::Histogram::mean (double above) const
{
    double e = 0, c = 0;
    for (int i = 0; i < bins; ++i) if (const double v = n[(size_t) i].load (std::memory_order_relaxed); v > 0 && level (i) > above) { e += v * fromLufs (level (i)); c += v; }
    return c > 0 ? toLufs (e / c) : -INFINITY;
}

double LoudnessMeter::integrated() const { const double g = blocks.mean (-70); return std::isfinite (g) ? blocks.mean (g - 10) : g; }

double LoudnessMeter::range() const
{
    const double gate = shorts.mean (-70) - 20; if (! std::isfinite (gate)) return 0;
    int64 total = 0; for (int i = 0; i < bins; ++i) if (Histogram::level (i) > gate) total += shorts.n[(size_t) i];
    if (total < 2) return 0;
    auto at = [&] (double q) { int64 c = 0; const auto want = (int64) std::llround ((double) (total - 1) * q); for (int i = 0; i < bins; ++i) if (Histogram::level (i) > gate && (c += shorts.n[(size_t) i]) > want) return Histogram::level (i); return Histogram::level (bins - 1); };
    return at (0.95) - at (0.1);
}

LoudnessReport LoudnessMeter::report() const { return { integrated(), range(), gainToDb (truePeak), gainToDb (samplePeak), clipped }; }
} // namespace yosegi
