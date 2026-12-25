#include "Analysis.h"
#include "Dsp.h"
#include "Spectral.h"
#include <array>
#include <numeric>

namespace yosegi
{
static std::vector<float> mono (const Span& s)
{
    const auto f = PcmFile::open (s.source); if (! f) throw std::runtime_error ("The audio for this clip is missing"); const int64 n = std::max<int64> (0, std::min (s.end, f->frames) - s.start); constexpr int B = 1 << 16; std::vector<float> L ((size_t) n), R (B);
    for (int64 i = 0; i < n; i += B) { const int k = (int) std::min<int64> (B, n - i); f->read (s.start + i, k, L.data() + i, R.data()); for (int j = 0; j < k; ++j) L[(size_t) (i + j)] = (L[(size_t) (i + j)] + R[(size_t) j]) * 0.5f; } return L;
}
/** Reads a stretch of a recording piece by piece, in mono, with silence on both sides of it. */
struct Pieces
{
    explicit Pieces (const Span& s) : file (PcmFile::open (s.source)), start (s.start) { if (! file) throw std::runtime_error ("The audio for this clip is missing"); size = std::max<int64> (0, std::min (s.end, file->frames) - s.start); }
    void operator() (int64 at, int n, float* out) { std::fill_n (out, n, 0.f); const int64 a = std::max<int64> (at, 0), b = std::min (at + n, size); if (b <= a) return; const int k = (int) (b - a); if ((int) right.size() < k) right.resize ((size_t) k); out += a - at; file->read (start + a, k, out, right.data()); for (int i = 0; i < k; ++i) out[i] = (out[i] + right[(size_t) i]) * 0.5f; }
    std::shared_ptr<const PcmFile> file; int64 start, size; std::vector<float> right;
};
/** Plain decimation after a windowed-sinc low-pass, good enough for comparing recordings. */
static std::vector<float> decimate (const std::vector<float>& x, int k, const Job& job)
{
    if (k <= 1) return x; const int half = 8 * k; std::vector<float> h ((size_t) (2 * half + 1)); float sum = 0; for (int i = -half; i <= half; ++i) { const double t = (double) i / k * 0.9; sum += h[(size_t) (i + half)] = (float) ((i == 0 ? 1 : std::sin (pi * t) / (pi * t)) * (0.5 + 0.5 * std::cos (pi * i / (half + 1)))); } for (auto& v : h) v /= sum;
    std::vector<float> y (x.size() / (size_t) k); const auto n = (int64) x.size(); for (size_t i = 0; i < y.size(); ++i) { if ((i & 0xffff) == 0) job.check(); const int64 c = (int64) i * k; float s = 0; for (int j = -half; j <= half; ++j) if (const int64 p = c + j; p >= 0 && p < n) s += x[(size_t) p] * h[(size_t) (j + half)]; y[i] = s; } return y;
}

/** Spectral flux on 40 mel bands, one value per hop, with the slow trend removed. */
template <typename Read> static std::vector<double> onsets (Read&& read, int64 size, double sr, int N, int hop, const Job& job, double* unit = nullptr)
{
    const FFT fft (N); const auto win = makeWindow (Window::hann, N); constexpr int bands = 40; auto mel = [] (double f) { return 2595 * std::log10 (1 + f / 700); }; const double top = mel (std::min (sr / 2, 11000.0));
    std::vector<int> band ((size_t) N / 2 + 1); std::vector<double> width (bands); for (int k = 0; k <= N / 2; ++k) { const double m = mel (k * sr / N); band[(size_t) k] = m >= top || k == 0 ? -1 : (int) (m / top * bands); if (band[(size_t) k] >= 0) ++width[(size_t) band[(size_t) k]]; }
    const auto n = size / hop + 1; std::vector<double> out ((size_t) n); std::vector<double> last (bands, -100.0), now (bands), re ((size_t) N), im ((size_t) N); double peak = 1e-9; std::vector<float> piece ((size_t) N), levels ((size_t) n * bands);
    for (int64 t = 0; t < n; ++t)
    {
        if ((t & 255) == 0) job.check(); read (t * hop - N / 2, N, piece.data()); for (size_t i = 0; i < (size_t) N; ++i) { re[i] = piece[i] * win[i]; im[i] = 0; } fft.forward (re.data(), im.data()); std::fill (now.begin(), now.end(), 0.0);
        for (int k = 1; k <= N / 2; ++k) if (const int b = band[(size_t) k]; b >= 0) now[(size_t) b] += re[(size_t) k] * re[(size_t) k] + im[(size_t) k] * im[(size_t) k]; for (int b = 0; b < bands; ++b) { now[(size_t) b] /= std::max (1.0, width[(size_t) b]); peak = std::max (peak, now[(size_t) b]); levels[(size_t) (t * bands + b)] = (float) now[(size_t) b]; }
    }
    for (int64 t = 0; t < n; ++t) { double s = 0; for (int b = 0; b < bands; ++b) { const double db = std::max (-80.0, 10 * std::log10 (levels[(size_t) (t * bands + b)] / peak + 1e-12)); if (t > 0) s += std::max (0.0, db - last[(size_t) b]); last[(size_t) b] = db; } out[(size_t) t] = s / bands; }
    const auto w = std::max<int64> (1, (int64) (0.4 * sr / hop)); std::vector<double> sum ((size_t) n + 1); for (size_t i = 0; i < out.size(); ++i) sum[i + 1] = sum[i] + out[i];
    for (int64 t = 0; t < n; ++t) { const int64 a = std::max<int64> (0, t - w / 2), b = std::min (n, t + w / 2 + 1); out[(size_t) t] = std::max (0.0, out[(size_t) t] - 0.6 * (sum[(size_t) b] - sum[(size_t) a]) / (double) (b - a)); }
    double e = 0; for (double v : out) e += v * v; const double k = 1 / std::sqrt (e / (double) n + 1e-18); for (auto& v : out) v *= k; if (unit) *unit = 1 / k; return out;
}

/** Lag at which b matches a, and how far that peak stands above the next one. */
template <typename V> static std::pair<int64, double> correlate (const V& a, const V& b, bool whiten)
{
    const int n = juce::nextPowerOfTwo ((int) (a.size() + b.size())); const FFT fft (n); std::vector<float> re ((size_t) n), im ((size_t) n); for (size_t i = 0; i < a.size(); ++i) re[i] = (float) a[i]; for (size_t i = 0; i < b.size(); ++i) im[i] = (float) b[i]; fft.forward (re.data(), im.data());
    for (int k = 0; k <= n / 2; ++k) // both spectra come out of one transform by symmetry
    {
        const auto i = (size_t) k, j = (size_t) ((n - k) & (n - 1)); const std::complex<double> z (re[i], im[i]), y (re[j], -im[j]), A = (z + y) * 0.5, B = (z - y) * std::complex<double> (0, -0.5); auto c = A * std::conj (B); if (whiten) c /= std::pow (std::abs (c), 0.7) + 1e-12;
        re[i] = (float) c.real(); im[i] = (float) c.imag(); re[j] = (float) c.real(); im[j] = (float) -c.imag();
    }
    fft.inverse (re.data(), im.data()); const auto p = (int64) (std::max_element (re.begin(), re.end()) - re.begin()); const int64 guard = std::max (3, n / 2000); double next = -1e30; for (int64 i = guard; i < n - guard; ++i) next = std::max (next, (double) re[(size_t) ((p + i) & (n - 1))]);
    const double top = re[(size_t) p]; return { p < (int64) a.size() ? p : p - n, top > 0 ? (top - next) / top : 0 };
}

Alignment align (const Span& ref, const Span& tgt, int rate, const Job& job)
{
    const auto a = mono (ref), b = mono (tgt); auto silent = [] (auto& x) { return std::none_of (x.begin(), x.end(), [] (float v) { return v != 0; }); };
    if ((int) std::min (a.size(), b.size()) < rate / 2 || silent (a) || silent (b)) throw std::runtime_error ("Both clips need at least half a second of sound");
    job.update (0.1, "Comparing waveforms"); const int k = std::max (1, rate / 11025); const auto la = decimate (a, k, job), lb = decimate (b, k, job); job.update (0.3, "Comparing waveforms"); const auto [lag, conf] = correlate (la, lb, true);
    if (conf > 0.25)
    {
        const int64 coarse = lag * k, reach = 3 * k + 8, n = std::min<int64> (rate * 20, (int64) b.size()); int64 s = 0; // refine on the loudest stretch
        if ((int64) b.size() > n) { double best = -1, e = 0; const int64 h = 4096; std::vector<double> en; for (int64 i = 0; i + h <= (int64) b.size(); i += h) { double q = 0; for (int64 j = i; j < i + h; j += 4) q += (double) b[(size_t) j] * b[(size_t) j]; en.push_back (q); } const auto w = (size_t) (n / h); for (size_t i = 0; i < en.size(); ++i) { e += en[i]; if (i >= w) e -= en[i - w]; if (i + 1 >= w && e > best) { best = e; s = (int64) (i + 1 - w) * h; } } }
        double best = -1e30; int64 at = coarse; for (int64 d = coarse - reach; d <= coarse + reach; ++d) { job.check(); const int64 i0 = std::max<int64> (0, -(s + d)), i1 = std::min (n, (int64) a.size() - s - d); if (i1 - i0 < rate / 4) continue; double v = 0; for (int64 i = i0; i < i1; ++i) v += (double) b[(size_t) (s + i)] * a[(size_t) (s + d + i)]; v /= (double) (i1 - i0); if (v > best) { best = v; at = d; } }
        return { at, std::min (1.0, conf * 1.5), true };
    }
    job.update (0.6, "Comparing rhythm"); constexpr int hop = 64; const double lr = (double) rate / k; auto from = [] (const std::vector<float>& x) { return [&x] (int64 at, int m, float* out) { for (int i = 0; i < m; ++i) { const int64 p = at + i; out[i] = p >= 0 && p < (int64) x.size() ? x[(size_t) p] : 0.f; } }; }; const auto ea = onsets (from (la), (int64) la.size(), lr, 512, hop, job), eb = onsets (from (lb), (int64) lb.size(), lr, 512, hop, job); const auto [l2, c2] = correlate (ea, eb, false); return { l2 * hop * k, std::max (0.0, c2), false };
}

Beats findBeats (const Span& s, int rate, const Job& job)
{
    Pieces x (s); if (x.size < rate * 2) throw std::runtime_error ("Beat detection needs at least two seconds of sound"); job.update (0.2, "Finding beats");
    const int hop = juce::nextPowerOfTwo (rate / 100) / 2; const double fps = (double) rate / hop; const auto e = onsets (x, x.size, rate, hop * 8, hop, job); const auto n = (int) e.size(); if (std::accumulate (e.begin(), e.end(), 0.0) <= 0) throw std::runtime_error ("No beats were found in this clip"); job.update (0.6, "Finding beats");
    // Tempo: autocorrelation weighted toward 120 BPM, as people tend to tap.
    double best = 0, period = fps / 2; for (int lag = (int) (fps * 60 / 260); lag < std::min (n - 1, (int) (fps * 60 / 40)); ++lag) { job.check(); double r = 0; for (int i = lag; i < n; ++i) r += e[(size_t) i] * e[(size_t) (i - lag)]; const double o = std::log2 (60 * fps / lag / 120); r *= std::exp (-0.5 * o * o) / (n - lag); if (r > best) { best = r; period = lag; } }
    // Beats: dynamic programming that rewards onsets and an even spacing.
    std::vector<double> local ((size_t) n), score ((size_t) n); std::vector<int> from ((size_t) n, -1); const int P = (int) std::lround (period); job.check(); for (int i = 0; i < n; ++i) for (int j = -P; j <= P; ++j) if (i + j >= 0 && i + j < n) { const double u = 32.0 * j / P; if (std::abs (u) < 6) local[(size_t) i] += e[(size_t) (i + j)] * std::exp (-0.5 * u * u); }
    for (int i = 0; i < n; ++i) { if ((i & 0xfff) == 0) job.check(); double top = 0; for (int j = std::max (0, i - 2 * P); j <= i - P / 2; ++j) { const double l = std::log ((i - j) / period), v = score[(size_t) j] - 100 * l * l; if (v > top) { top = v; from[(size_t) i] = j; } } score[(size_t) i] = local[(size_t) i] + top; }
    int at = (int) (std::max_element (score.begin() + std::max (0, n - 1 - 2 * P), score.end()) - score.begin()); std::vector<double> f; for (; at >= 0; at = from[(size_t) at]) f.push_back (at * (double) hop); std::reverse (f.begin(), f.end());
    double floor = 0; for (double v : local) floor += v; floor = floor / n * 0.5; while (f.size() > 2 && local[(size_t) (f.front() / hop)] < floor) f.erase (f.begin()); while (f.size() > 2 && local[(size_t) (f.back() / hop)] < floor) f.pop_back();
    // A line through all beats is steadier than one lag of the autocorrelation.
    Beats out; const auto m = (double) f.size(); double sx = 0, sy = 0, sxy = 0, sxx = 0; for (size_t i = 0; i < f.size(); ++i) { sx += (double) i; sy += f[i]; sxy += (double) i * f[i]; sxx += (double) (i * i); out.frames.push_back (s.start + (int64) f[i]); } const double slope = m > 4 ? (m * sxy - sx * sy) / (m * sxx - sx * sx) : period * hop; out.bpm = std::round (6000.0 * rate / slope) / 100; return out;
}

SoundMap mapSound (const Span& s, int rate, const Job& job, bool strokes)
{
    const auto f = PcmFile::open (s.source); if (! f) throw std::runtime_error ("The audio for this clip is missing"); SoundMap m; m.rate = rate; m.frames = s.end - s.start; m.hop = std::max (1, rate / 500); job.update (0.05, "Listening");
    std::vector<float> l ((size_t) m.hop), r (l); for (int64 a = 0; a < m.frames; a += m.hop) { if ((m.level.size() & 0xfff) == 0) job.update (0.05 + (strokes ? 0.1 : 0.9) * (double) a / (double) std::max<int64> (1, m.frames)); const int n = (int) std::min<int64> (m.hop, m.frames - a); f->read (s.start + a, n, l.data(), r.data()); float top = 0; for (int i = 0; i < n; ++i) top = std::max ({ top, std::abs (l[(size_t) i]), std::abs (r[(size_t) i]) }); m.level.push_back ((float) std::max (-120.0, gainToDb (top))); } job.check(); if (! strokes) return m;
    // Strokes: moments where many bands get louder at once. The place found this way is a few milliseconds rough.
    Pieces x (s); const int hop = std::max (16, juce::nextPowerOfTwo (rate / 400)), N = hop * 8; double unit = 0; const auto e = onsets (x, x.size, rate, N, hop, job, &unit); job.update (0.8, "Finding strokes"); const int n = (int) e.size(), wide = std::max (1, (int) (0.025 * rate / hop)); const int ms = std::max (1, rate / 1000);
    // Energy of the sound, of its first difference and of its second, summed up. A low note that is still ringing hardly shows in the last, where the attack of a stroke stands out. A soft low stroke under a high tone shows best in the first.
    // Only the 28 ms on both sides of a stroke are looked at.
    const int reach = 28 * ms, span = reach * 2; std::array<std::vector<double>, 3> sum; for (auto& q : sum) q.resize ((size_t) span + 1); std::vector<float> close ((size_t) span + 2); int64 base = 0;
    auto look = [&] (int64 mid) { base = mid - reach; x (base - 2, span + 2, close.data()); for (size_t i = 0; i < (size_t) span; ++i) { const int64 at = base + (int64) i; const bool in = at >= 0 && at < x.size; const double x0 = close[i + 2], x1 = close[i + 1], x2 = close[i], d[] { x0, x0 - x1, x0 - 2 * x1 + x2 }; for (size_t k = 0; k < 3; ++k) sum[k][i + 1] = sum[k][i] + (in ? d[k] * d[k] : 0); } };
    auto within = [&] (size_t k, int64 from, int64 to) { return sum[k][(size_t) std::clamp<int64> (to - base, 0, span)] - sum[k][(size_t) std::clamp<int64> (from - base, 0, span)]; };
    for (int i = 0; i < n; ++i)
    {
        const double v = e[(size_t) i]; if (v < 0.25 || v * unit < 2) continue; /* hiss alone flickers by up to 1.4 dB */ bool top = true; for (int k = std::max (0, i - wide); k <= std::min (n - 1, i + wide) && top; ++k) top = e[(size_t) k] < v || (e[(size_t) k] == v && k >= i); if (! top) continue;
        // The exact beginning: where the three milliseconds that follow outweigh the three before by the most.
        const int64 mid = (int64) i * hop, lo = mid - 25 * ms, hi = mid + 25 * ms; if (mid < N || mid > m.frames - N) continue; /* the ends of the recording look like events themselves */ look (mid); const int step = std::max (1, ms / 8); int64 at = mid; double best = 0; for (size_t k = 0; k < 3; ++k)
        {
            double most = 0; for (int64 a = lo; a <= hi; a += step) most = std::max (most, within (k, a, a + 3 * ms)); if (most < 1e-14) continue;
            for (int64 a = lo; a <= hi; a += step) if (const double jump = (within (k, a, a + 3 * ms) + most * 0.003) / (within (k, a - 3 * ms, a) + most * 0.003); jump > best) { best = jump; at = a; }
        } if (best <= 0) continue; at = std::clamp<int64> (at - ms / 4, 0, m.frames - 1);
        if (! m.strokes.empty() && at - m.strokes.back().frame < 8 * ms) { if ((float) v > m.strokes.back().strength) m.strokes.back() = { at, (float) v, (float) (v * unit) }; } else m.strokes.push_back ({ at, (float) v, (float) (v * unit) });
    } m.complete = true; return m;
}

std::vector<Stretch> soundIn (const SoundMap& m, double db, double gap, double before, double after)
{
    std::vector<Stretch> r; const auto n = (int64) m.level.size(); bool open = false; int64 from = 0;
    // Sound has to reach the threshold to count, and lasts until it has fallen 6 dB below it.
    for (int64 i = 0; i <= n; ++i) { const float v = i < n ? m.level[(size_t) i] : -200.f; if (! open && v >= db) { open = true; from = i; } else if (open && v < db - 6) { open = false; r.push_back ({ from * m.hop, std::min (m.frames, i * m.hop) }); } }
    std::vector<Stretch> out; const auto bridge = (int64) (gap * m.rate), a = (int64) (before * m.rate), b = (int64) (after * m.rate); std::vector<Stretch> joined; for (auto& q : r) if (! joined.empty() && q.first - joined.back().second < bridge) joined.back().second = q.second; else joined.push_back (q);
    for (auto& q : joined) { const Stretch w { std::max<int64> (0, q.first - a), std::min (m.frames, q.second + b) }; if (! out.empty() && w.first <= out.back().second) out.back().second = std::max (out.back().second, w.second); else out.push_back (w); } return out;
}

std::vector<int64> strokesIn (const SoundMap& m, double sensitivity, double shortest)
{
    const double least = 14 * std::pow (0.02, juce::jlimit (0.0, 100.0, sensitivity) / 100); const auto apart = (int64) (shortest * m.rate); std::vector<SoundMap::Stroke> kept; for (auto& s : m.strokes) { if (s.strength < least) continue; if (! kept.empty() && s.frame - kept.back().frame < apart) { if (s.strength > kept.back().strength * 2) kept.back() = s; continue; } kept.push_back (s); } std::vector<int64> r; for (auto& s : kept) r.push_back (s.frame); return r;
}
} // namespace yosegi
