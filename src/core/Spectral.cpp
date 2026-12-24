#include "Spectral.h"
#include "Dsp.h"
#include "Stretch.h"

namespace yosegi
{
const char* windowLabel (Window w) { static const char* n[] { "Hann", "Hamming", "Blackman", "Blackman-Harris", "Kaiser", "Rectangular" }; return n[(int) w]; }
std::vector<float> makeWindow (Window w, int n)
{
    static const std::vector<double> terms[] { { 0.5, 0.5 }, { 0.54, 0.46 }, { 0.42, 0.5, 0.08 }, { 0.35875, 0.48829, 0.14128, 0.01168 }, {}, { 1 } }; std::vector<float> v ((size_t) n); const auto& c = terms[(int) w];
    for (int i = 0; i < n; ++i) { double s = 0; for (size_t k = 0; k < c.size(); ++k) s += (k & 1 ? -c[k] : c[k]) * std::cos (2 * pi * (double) k * i / n); if (w == Window::kaiser) { const double u = 2.0 * i / n - 1; s = bessel0 (9 * std::sqrt (1 - u * u)) / bessel0 (9); } v[(size_t) i] = (float) s; }
    return v;
}

Spectrogram analyse (const PcmFile& f, const SpectrogramRequest& q, const std::function<bool()>& cancelled)
{
    Spectrogram s; const int N = juce::jlimit (128, 32768, juce::nextPowerOfTwo (q.fft)), hop = std::max (1, q.hop); const int64 a = std::clamp<int64> (q.start, 0, f.frames), b = std::clamp<int64> (q.end, a + 1, std::max (a + 1, f.frames));
    const int64 n = (b - a + hop - 1) / hop, group = std::max<int64> (1, (n + std::max (1, q.cols) - 1) / std::max (1, q.cols)); s.fft = N; s.bins = N / 2 + 1; s.cols = (int) ((n + group - 1) / group); s.framesPerCol = (double) (hop * group); s.start = a + (group - 1) * hop / 2; s.db.assign ((size_t) s.cols * (size_t) s.bins, 0.f);
    const auto win = makeWindow (q.window, N); double sum = 0; for (float v : win) sum += v; const float scale = (float) (4 / (sum * sum)); const FFT fft (N); const auto H = (size_t) s.bins;
    parallel (s.cols, [&] (int64 c0, int64 c1)
    {
        std::vector<float> L ((size_t) N), R ((size_t) N), re ((size_t) N), im ((size_t) N), power (H * 2);
        auto mono = [&] (int64 frame, std::vector<float>& to) { f.read (a + frame * hop - N / 2, N, L.data(), R.data()); for (size_t i = 0; i < (size_t) N; ++i) to[i] = win[i] * (q.channel == 1 ? L[i] : q.channel == 2 ? R[i] : q.channel == 3 ? (L[i] - R[i]) * 0.5f : (L[i] + R[i]) * 0.5f); };
        // Two real frames share one complex transform.
        for (int64 c = c0; c < c1; ++c)
        {
            if ((c & 15) == 0 && cancelled && cancelled()) return; float* out = s.db.data() + (size_t) c * H; std::fill_n (out, H, 0.f);
            for (int64 g = c * group, e = std::min (n, g + group); g < e; g += 2)
            {
                mono (g, re); if (g + 1 < e) mono (g + 1, im); else std::fill (im.begin(), im.end(), 0.f); fft.forward (re.data(), im.data());
                for (size_t k = 0; k < H; ++k) { const size_t j = ((size_t) N - k) & (size_t) (N - 1); const float ar = re[k] + re[j], ai = im[k] - im[j], br = im[k] + im[j], bi = re[j] - re[k]; out[k] = std::max ({ out[k], (ar * ar + ai * ai) * 0.25f, (br * br + bi * bi) * 0.25f }); }
            }
            for (size_t k = 0; k < H; ++k) out[k] = 10 * std::log10 (out[k] * scale + 1e-16f);
        }
    });
    return s;
}

void applyEdit (float* data, int ch, int64 frames, double sr, const SpectralEdit& e, const std::function<bool()>& cancelled)
{
    // out = x + ISTFT ((G - 1) * STFT (x)): audio that is not changed is never resynthesised.
    const int N = juce::jlimit (512, 8192, juce::nextPowerOfTwo (e.fftSize)), hop = N / 4; const int64 a = std::clamp<int64> (e.start, 0, frames), b = std::clamp<int64> (e.end, 0, frames); if (b <= a) return;
    const double g = (e.gainDb <= -96 ? 0 : dbToGain (e.gainDb)) - 1, soft = 1.5 * sr / N; std::vector<double> mask ((size_t) N / 2 + 1);
    for (int k = 0; k <= N / 2; ++k) { const double f = k * sr / N, up = e.low > soft ? juce::jlimit (0.0, 1.0, (f - (e.low - soft)) / soft) : 1, dn = e.high < sr / 2 - soft ? juce::jlimit (0.0, 1.0, (e.high + soft - f) / soft) : 1; mask[(size_t) k] = g * (0.5 - 0.5 * std::cos (pi * up)) * (0.5 - 0.5 * std::cos (pi * dn)); }
    const auto win = makeWindow (Window::hann, N); const FFT fft (N); const int64 pad = N, from = std::max<int64> (0, a - pad), to = std::min (frames, b + pad); std::vector<float> src (data + from * ch, data + to * ch); // reads must not see samples already changed
    const int64 k0 = (-N) / hop + 1, k1 = (b - a - 1) / hop + 1, span = b - a; const int64 ramp = std::min<int64> ((int64) (0.004 * sr), span / 2); std::vector<double> add ((size_t) (span * ch));
    std::vector<double> re ((size_t) N), im ((size_t) N);
    for (int64 k = k0; k < k1; ++k)
    {
        if ((k & 63) == 0 && cancelled && cancelled()) return; const int64 at = a + k * hop;
        for (int i = 0; i < N; ++i) { const int64 p = at + i - from; const bool in = p >= 0 && p < to - from; re[(size_t) i] = in ? src[(size_t) (p * ch)] * win[(size_t) i] : 0; im[(size_t) i] = in && ch > 1 ? src[(size_t) (p * ch + 1)] * win[(size_t) i] : 0; }
        fft.forward (re.data(), im.data()); for (int i = 0; i < N; ++i) { const double m = mask[(size_t) (i <= N / 2 ? i : N - i)]; re[(size_t) i] *= m; im[(size_t) i] *= m; } fft.inverse (re.data(), im.data());
        for (int i = 0; i < N; ++i) if (const int64 t = at + i - a; t >= 0 && t < span) { add[(size_t) (t * ch)] += re[(size_t) i] * win[(size_t) i] / 1.5; if (ch > 1) add[(size_t) (t * ch + 1)] += im[(size_t) i] * win[(size_t) i] / 1.5; }
    }
    for (int64 t = 0; t < span; ++t) { const int64 edge = std::min (t, span - 1 - t); const double env = edge < ramp ? 0.5 - 0.5 * std::cos (pi * (edge + 0.5) / (double) ramp) : 1; for (int c = 0; c < ch; ++c) data[(a + t) * ch + c] += (float) (add[(size_t) (t * ch + c)] * env); }
}

void resample (const PcmFile& f, double step, int64 outFrames, const std::function<void (const float*, int64)>& write, const Job& job)
{
    // Kaiser-windowed sinc, 64 zero crossings, 1024 phases with linear interpolation between them.
    constexpr int half = 32, phases = 1024; const double cut = std::min (1.0, 1 / step) * 0.97; const int reach = (int) std::ceil (half / std::min (1.0, 1 / step)); const int taps = reach * 2;
    std::vector<float> table ((size_t) ((phases + 1) * taps));
    parallel (phases + 1, [&] (int64 p0, int64 p1) { for (int64 p = p0; p < p1; ++p) { double sum = 0; float* row = table.data() + p * taps; for (int t = 0; t < taps; ++t) { const double x = t - (reach - 1) - (double) p / phases, u = x / reach, v = std::abs (u) >= 1 ? 0 : (x == 0 ? 1 : std::sin (pi * x * cut) / (pi * x * cut)) * bessel0 (10 * std::sqrt (1 - u * u)); row[t] = (float) v; sum += v; } for (int t = 0; t < taps; ++t) row[t] = (float) (row[t] / sum); } });
    constexpr int64 chunk = 1 << 17; std::vector<float> out ((size_t) (chunk * f.channels));
    for (int64 s = 0; s < outFrames; s += chunk)
    {
        const int64 n = std::min (chunk, outFrames - s); job.update ((double) s / (double) outFrames, "Changing speed");
        parallel (n, [&] (int64 a, int64 b)
        {
            std::vector<float> L ((size_t) taps), R ((size_t) taps);
            for (int64 i = a; i < b; ++i)
            {
                const double x = (double) (s + i) * step, ph = (x - std::floor (x)) * phases; const auto base = (int64) std::floor (x); const int p = (int) ph; const float w = (float) (ph - p); const float *r0 = table.data() + (int64) p * taps, *r1 = r0 + taps; f.read (base - (reach - 1), taps, L.data(), R.data()); float l = 0, r = 0;
                for (int t = 0; t < taps; ++t) { const float c = r0[t] + (r1[t] - r0[t]) * w; l += L[(size_t) t] * c; r += R[(size_t) t] * c; }
                out[(size_t) (i * f.channels)] = l; if (f.channels > 1) out[(size_t) (i * f.channels + 1)] = r;
            }
        });
        write (out.data(), n * f.channels);
    }
}

static Source cached (const String& key, int channels, const std::function<void (const juce::File&)>& make)
{
    const auto f = Folders::cache ("clips").getChildFile (cacheKey (key) + ".f32"); if (! f.existsAsFile()) make (f); f.setLastModificationTime (juce::Time::getCurrentTime()); return { f.getFullPathName(), f.getSize() / (4 * channels), channels };
}
static std::shared_ptr<const PcmFile> need (const Source& s) { auto f = PcmFile::open (s); if (! f) throw std::runtime_error ("The audio for this clip is missing"); return f; }

static Source stretch (const Source& s, int rate, double speed, double semitones, bool keep, const Job& job)
{
    if (speed == 1 && semitones == 0) return s;
    if (speed < 0.25 || speed > 4 || std::abs (semitones) > 24) throw std::runtime_error ("Speed must be 25 to 400 % and pitch within 24 semitones");
    const auto want = std::max<int64> (1, (int64) std::llround ((double) s.frames / speed));
    return cached ("speed2|" + s.path + "|" + String (rate) + "|" + String (speed, 8) + "|" + String (semitones, 5) + "|" + String ((int) keep), s.channels, [&] (const juce::File& f)
    {
        PcmWriter w (f); if (! keep && semitones == 0) { resample (*need (s), speed, want, [&] (auto* x, int64 n) { w.write (x, n); }, job); w.finish(); return; }
        // Pitch is a change of speed that is then undone by stretching.
        const double pitch = std::pow (2.0, semitones / 12) * (keep ? 1 : speed), tempo = speed / pitch; const auto scratch = f.getSiblingFile (f.getFileNameWithoutExtension() + "." + newId().substring (0, 6) + ".layer"); const auto input = need (s);
        if (std::abs (pitch - 1) < 1e-9) { stretchTime (*input, tempo, rate, want, scratch, [&] (auto* x, int64 n) { w.write (x, n); }, job); w.finish(); return; }
        const auto middle = f.getSiblingFile (f.getFileNameWithoutExtension() + "." + newId().substring (0, 6) + ".mid"); struct Clean { juce::File f; ~Clean() { f.deleteFile(); } } clean { middle }; const auto frames = (int64) std::ceil ((double) want * pitch) + 64;
        { PcmWriter t (middle); stretchTime (*input, tempo, rate, frames, scratch, [&] (auto* x, int64 n) { t.write (x, n); }, { [&] (double p, const String& m) { if (job.progress) job.progress (p * 0.85, m); }, job.cancelled }); t.finish(); }
        resample (*need ({ middle.getFullPathName(), frames, s.channels }), pitch, want, [&] (auto* x, int64 n) { w.write (x, n); }, { [&] (double p, const String& m) { if (job.progress) job.progress (0.85 + p * 0.15, m); }, job.cancelled }); w.finish();
    });
}

std::pair<Source, Source> renderRecipe (const Source& media, int rate, const Recipe& r, const Job& job)
{
    Source base = media, wet = media; const int ch = media.channels;
    if (! r.edits.empty())
    {
        String key = "edit1|" + media.path + "|" + String (rate); for (auto& e : r.edits) key << "|" << e.start << "," << e.end << "," << String (e.low, 3) << "," << String (e.high, 3) << "," << String (e.gainDb, 3) << "," << e.fftSize;
        wet = cached (key, ch, [&] (const juce::File& f)
        {
            const auto src = need (media); const auto part = f.getSiblingFile (f.getFileNameWithoutExtension() + "." + newId().substring (0, 6) + ".part"); struct Clean { juce::File f; ~Clean() { f.deleteFile(); } } clean { part };
            if (! juce::File (media.path).copyFileTo (part)) throw std::runtime_error ("The disk is full or cannot be written");
            {
                juce::MemoryMappedFile m (part, juce::MemoryMappedFile::readWrite); auto* x = static_cast<float*> (m.getData()); if (x == nullptr) throw std::runtime_error ("Not enough memory to edit this clip");
                // Later edits see the result of earlier ones, as they do on screen.
                for (size_t i = 0; i < r.edits.size(); ++i) { applyEdit (x, ch, media.frames, rate, r.edits[i], job.cancelled); job.update ((double) (i + 1) / (double) r.edits.size() * 0.6, "Editing the spectrum"); }
            }
            if (! part.moveFileTo (f) && ! f.existsAsFile()) throw std::runtime_error ("Could not save the edited clip");
        });
    }
    if (r.reversed)
    {
        auto flip = [&] (const Source& s) { return cached ("rev1|" + s.path, ch, [&] (const juce::File& f) { const auto src = need (s); PcmWriter w (f); std::vector<float> buf (1 << 16); size_t n = 0; for (int64 i = s.frames; --i >= 0;) { for (int c = 0; c < ch; ++c) buf[n++] = src->data()[i * ch + c]; if (n == buf.size()) { w.write (buf.data(), (int64) n); n = 0; job.check(); } } w.write (buf.data(), (int64) n); w.finish(); }); };
        const bool same = wet == base; base = flip (base); wet = same ? base : flip (wet);
    }
    const bool same = wet == base; const auto dry = stretch (base, rate, r.speed, r.semitones, r.keepPitch, job); return { same ? dry : stretch (wet, rate, r.speed, r.semitones, r.keepPitch, job), dry };
}
} // namespace yosegi
