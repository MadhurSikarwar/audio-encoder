#include "FxParts.h"

namespace yosegi
{
namespace
{
/** Moves a sung or played line to the notes of a scale.
    The pitch is measured from how the waveform repeats. The sound is then rebuilt from single periods set closer together or further apart,
    which changes the pitch and leaves the shape of each period, and with it the character of the voice, alone. */
class PitchCorrector final : public Processor
{
public:
    explicit PitchCorrector (double r) : sr (r), shrink (std::max (1, (int) (r / 11000))), in { std::vector<float> (ring), std::vector<float> (ring) }, out { std::vector<double> (ring), std::vector<double> (ring) }, mono (ring), low (ring), periods (ring / hop) {}
    int latency() const override { return delay; }
    void update (const FxParams& x) override { p = x.p; }
    void reset() override
    {
        for (auto& v : in) std::fill (v.begin(), v.end(), 0.f); for (auto& v : out) std::fill (v.begin(), v.end(), 0.0); std::fill (mono.begin(), mono.end(), 0.f); std::fill (low.begin(), low.end(), 0.f); std::fill (periods.begin(), periods.end(), 0.f);
        now = 0; here = 0; before = -rest; mark = -1; shift = 0; note = -1; lp1 = lp2 = 0; voiced = false;
    }
    void process (float* L, float* R, int n, const float*, const float*) override
    {
        const double k = std::exp (-2 * pi * 3500 / sr);
        for (int i = 0; i < n; ++i)
        {
            const auto w = slot (now); in[0][w] = L[i]; in[1][w] = R[i]; const double m = (L[i] + R[i]) * 0.5; mono[w] = (float) m; lp1 = m + (lp1 - m) * k; lp2 = lp1 + (lp2 - lp1) * k; low[w] = (float) lp2; ++now;
            if (now % hop == 0) { measure(); build(); }
            const auto r = slot (now - 1 - delay + ring); if (now > delay) { L[i] = (float) out[0][r]; R[i] = (float) out[1][r]; } else L[i] = R[i] = 0; out[0][r] = out[1][r] = 0;
        }
    }

private:
    static constexpr int ring = 1 << 14, hop = 256, delay = 3072, rest = 256, window = 1024;
    static size_t slot (int64 i) { return (size_t) (i & (ring - 1)); }
    double lowest() const { static const double f[] { 65, 95, 150 }; return f[juce::jlimit (0, 2, juce::roundToInt (p[5]))]; }
    double highest() const { static const double f[] { 420, 750, 1300 }; return f[juce::jlimit (0, 2, juce::roundToInt (p[5]))]; }

    /** Period in samples around the middle of the newest stretch, or 0 where nothing repeats. */
    void measure()
    {
        const int longest = (int) (sr / lowest()), shortest = std::max (8, (int) (sr / highest())), span = window + longest; const int64 from = now - span; float found = 0;
        if (from >= 0)
        {
            // How much the sound differs from itself one lag later, compared with the average over all shorter lags.
            const int c = shrink, top = longest / c + 2, len = window / c; double energy = 0; for (int i = 0; i < span; i += c) energy += (double) low[slot (from + i)] * low[slot (from + i)];
            if (energy / (span / c) > 1e-8)
            {
                double run = 0; diff[0] = 1; for (int t = 1; t < top; ++t) { double d = 0; for (int i = 0; i < len; ++i) { const double e = low[slot (from + i * c)] - low[slot (from + (i + t) * c)]; d += e * e; } run += d; diff[(size_t) t] = run > 0 ? d * t / run : 1; }
                int best = -1; for (int t = std::max (2, shortest / c); t + 1 < top; ++t) if (diff[(size_t) t] < 0.16) { while (t + 2 < top && diff[(size_t) t + 1] < diff[(size_t) t]) ++t; best = t; break; }
                if (best < 0) { int t0 = std::max (2, shortest / c); for (int t = t0; t + 1 < top; ++t) if (diff[(size_t) t] < diff[(size_t) t0]) t0 = t; if (diff[(size_t) t0] < 0.28 && voiced) best = t0; }
                if (best > 0)
                {
                    // Refined at the full rate, between samples.
                    auto differ = [&] (int t) { double d = 0; for (int i = 0; i < window; ++i) { const double e = low[slot (from + i)] - low[slot (from + i + t)]; d += e * e; } return d; }; int t = best * c; double d = 1e30; for (int q = std::max (4, best * c - c); q <= best * c + c; ++q) if (const double v = differ (q); v < d) { d = v; t = q; }
                    const double l = differ (t - 1), r = differ (t + 1), bend = l - 2 * d + r; found = (float) (t + (bend > 1e-12 ? juce::jlimit (-0.5, 0.5, 0.5 * (l - r) / bend) : 0));
                }
            }
        }
        voiced = found > 0; periods[(size_t) ((now / hop) % (ring / hop))] = found;
    }
    /** The measured period at a time, taking into account that a measurement describes the middle of what it saw. */
    double periodAt (double t) const { const int64 k = std::clamp<int64> ((int64) std::floor ((t + window * 0.75) / hop) + 1, now / hop - ring / hop + 1, now / hop); return periods[(size_t) (((k % (ring / hop)) + ring / hop) % (ring / hop))]; }

    bool allowed (int semitone) const
    {
        static const int scales[] { 0xfff, 0b101010110101, 0b010110101101, 0b100110101101, 0b001010010101, 0b010010101001 }; // chromatic, major, minor, harmonic minor, major and minor pentatonic, C in the lowest bit
        return scales[juce::jlimit (0, 5, juce::roundToInt (p[1]))] >> (((semitone - juce::roundToInt (p[0])) % 12 + 12) % 12) & 1;
    }
    /** Correction in semitones for a pitch, moving there at the chosen speed. */
    double correction (double hz, double seconds)
    {
        const double at = 69 + 12 * std::log2 (hz / p[4]); int best = juce::roundToInt (at); double d = 99; for (int s = (int) at - 7; s <= (int) at + 7; ++s) if (allowed (s)) { const double v = std::abs (s - at) - (s == note ? 0.15 : 0); if (v < d) { d = v; best = s; } }
        if (best != note) note = best; const double want = (best - at) * p[3] / 100, k = p[2] < 0.5 ? 0 : std::exp (-seconds / (p[2] / 1000)); shift = want + (shift - want) * k; reduction = (float) (shift * 100); return shift;
    }

    double sample (const std::vector<float>& x, double t) const
    {
        const auto i = (int64) std::floor (t); const double f = t - (double) i; if (f < 1e-9) return x[slot (i + ring)]; const double a = x[slot (i - 1 + ring)], b = x[slot (i + ring)], c = x[slot (i + 1 + ring)], d = x[slot (i + 2 + ring)], c1 = (c - a) / 2, c2 = a - 2.5 * b + 2 * c - d / 2, c3 = (d - a) / 2 + 1.5 * (b - c); return ((c3 * f + c2) * f + c1) * f + b;
    }
    /** Moves a mark so that the period around it matches the one before. */
    double align (double last, double guess, double period) const
    {
        const int reach = (int) (period / 8), half = (int) (period / 2); double best = -1e30; int by = 0;
        for (int s = -reach; s <= reach; ++s) { double c = 0, e = 1e-12; for (int i = -half; i < half; i += 2) { const double a = low[slot ((int64) std::lround (last) + i + ring)], b = low[slot ((int64) std::lround (guess) + s + i + ring)]; c += a * b; e += b * b; } c = c / std::sqrt (e) * (1 - 0.0004 * std::abs (s)); if (c > best) { best = c; by = s; } }
        return guess + by;
    }

    /** The point within one period where most of its energy lies. Cutting periods out around it keeps the upper harmonics intact. */
    double strongest (double from, double period) const
    {
        const int n = (int) period, half = std::max (2, n / 8); double e = 0, best = -1; int by = 0; const auto a = (int64) from - n / 2; for (int i = -half; i < half; ++i) { const double v = mono[slot (a + i + ring)]; e += v * v; }
        for (int i = 0; i < n; ++i) { if (e > best) { best = e; by = i; } const double in_ = mono[slot (a + i + half + ring)], out_ = mono[slot (a + i - half + ring)]; e += in_ * in_ - out_ * out_; } return (double) (a + by);
    }

    /** Lays down periods for as long as everything they need has arrived. */
    void build()
    {
        for (;;)
        {
            const double period = periodAt (here), step = period > 0 ? period : rest; if (here + 2.5 * step + window * 0.75 > (double) now) return;
            double next = here + step, from = here;
            if (period > 0)
            {
                // Marks sit one period apart in the recording. The one closest to the new position lends its period.
                if (mark < 0) mark = strongest (here, period); while (mark + period * 0.5 < here) { mark = align (mark, mark + period, period); } from = p[3] > 0 ? mark : here; next = here + period / std::pow (2.0, correction (sr / period, step / sr) / 12);
            }
            else { mark = -1; note = -1; shift = 0; reduction = 0; }
            const double left = here - before, right = next - here; const auto a = (int64) std::ceil (here - left), b = (int64) std::floor (next);
            for (int64 i = a; i <= b; ++i)
            {
                const double d = (double) i - here, w = d < 0 ? 0.5 + 0.5 * std::cos (pi * d / left) : 0.5 + 0.5 * std::cos (pi * d / right); if (w <= 0 || i < 0) continue;
                for (size_t c = 0; c < 2; ++c) out[c][slot (i)] += w * sample (in[c], from + d);
            }
            before = here; here = next;
        }
    }

    double sr; int shrink; std::array<std::vector<float>, 2> in; std::array<std::vector<double>, 2> out; std::vector<float> mono, low, periods; std::array<double, 12> p {}; std::array<double, 400> diff {};
    int64 now = 0; double here = 0, before = -rest, mark = -1, shift = 0, lp1 = 0, lp2 = 0; int note = -1; bool voiced = false;
};
} // namespace

std::unique_ptr<Processor> makePitch (double sr) { return std::make_unique<PitchCorrector> (sr); }
} // namespace yosegi
