#include "Render.h"

namespace yosegi
{
Render::Render (const Project& p, const String& target, PluginFactory* f, bool original) : engine (p.sampleRate, f) { engine.setTarget (target); engine.original = original; engine.setProject (p); engine.reset(); }

/** A mono file has one channel, so its loudness is half of what the same sound measures on two. */
static void measure (LoudnessMeter& m, const float* L, const float* R, int n, bool mono) { static constexpr float none[kBlock] {}; m.process (L, mono ? none : R, n); }

LoudnessReport Render::run (int64 start, int64 end, const Writer& write, const Hooks& h)
{
    if (end <= start) throw std::runtime_error ("There is nothing to render in this range");
    // A run-up lets gates, compressors and reverbs settle before a region in the middle of a song.
    const int64 preroll = std::min<int64> (start, (int64) std::ceil (engine.sr * 2 / kBlock) * kBlock), skip = preroll + engine.latency(), total = end - start; int64 done = 0;
    std::vector<float> out (kBlock * 2 * 32); size_t fill = 0; float L[kBlock], R[kBlock]; LoudnessMeter meter (engine.sr);
    for (int64 i = 0, blocks = 0; done < total; i += kBlock)
    {
        engine.process (start - preroll + i, kBlock, L, R); if (mono) for (int k = 0; k < kBlock; ++k) L[k] = R[k] = (L[k] + R[k]) * 0.5f; const int from = (int) std::clamp<int64> (skip - i, 0, kBlock); if (from == kBlock) continue;
        const int n = (int) std::min<int64> (kBlock - from, total - done); measure (meter, L + from, R + from, n, mono);
        for (int k = from; k < from + n; ++k) { out[fill++] = L[k]; out[fill++] = R[k]; } done += n;
        if (fill > out.size() - kBlock * 2 || done == total) { write (out.data(), (int64) fill); fill = 0; }
        if ((++blocks & 127) == 0) { if (h.cancelled && h.cancelled()) throw Cancelled(); if (h.progress) h.progress ((double) done / (double) total); }
    }
    return meter.report();
}

Normaliser::Normaliser (double sr, double gainDb, double ceilingDb, bool one) : meter (sr), limiter (makeProcessor (FxType::limiter, sr)), gain (dbToGain (gainDb)), skip (limiter->latency()), mono (one)
{
    limiter->update (FxParams (makeEffect (FxType::limiter, { { "ceiling", ceilingDb } }))); limiter->reset();
}
std::pair<const float*, int64> Normaliser::process (float* x, int64 frames)
{
    float L[kBlock], R[kBlock];
    for (int64 i = 0; i < frames; i += kBlock)
    {
        const int n = (int) std::min<int64> (kBlock, frames - i); for (int k = 0; k < n; ++k) { L[k] = (float) (x[(i + k) * 2] * gain); R[k] = (float) (x[(i + k) * 2 + 1] * gain); }
        limiter->process (L, R, n, L, R); for (int k = 0; k < n; ++k) { x[(i + k) * 2] = L[k]; x[(i + k) * 2 + 1] = R[k]; }
        if (const int s = (int) std::clamp<int64> (skip - i, 0, n); s < n) measure (meter, L + s, R + s, n - s, mono);
    }
    const auto s = std::min (skip, frames); skip -= s; return { x + s * 2, (frames - s) * 2 };
}

LoudnessReport bounceToFile (Render& r, int64 start, int64 end, const juce::File& out, std::optional<std::pair<double, double>> target, const Render::Hooks& h)
{
    PcmWriter w (out);
    if (! target) { const auto rep = r.run (start, end, [&] (auto* x, int64 n) { w.write (x, n); }, h); w.finish(); return rep; }
    const auto temp = out.getSiblingFile (out.getFileNameWithoutExtension() + ".pre.f32"); struct Remove { juce::File f; ~Remove() { f.deleteFile(); } } remove { temp }; LoudnessReport first;
    { PcmWriter t (temp); first = r.run (start, end, [&] (auto* x, int64 n) { t.write (x, n); }, { h.progress ? [&] (double p) { h.progress (p * 0.85); } : std::function<void (double)>(), h.cancelled }); t.finish(); }
    if (! std::isfinite (first.integrated)) throw std::runtime_error ("The mix is silent, so its loudness cannot be set");
    const int64 values = (end - start) * 2; std::vector<float> buf (1 << 16);
    auto pass = [&] (double gain, bool store)
    {
        Normaliser n (r.engine.sr, gain, target->second, r.mono); juce::FileInputStream in (temp);
        for (int64 left = values; left > 0;)
        {
            if (h.cancelled && h.cancelled()) throw Cancelled();
            std::fill (buf.begin(), buf.end(), 0.f); in.read (buf.data(), (int) (buf.size() * sizeof (float)));
            auto [x, count] = n.process (buf.data(), (int64) buf.size() / 2); count = std::min (count, left); if (store) w.write (x, count); left -= count;
        }
        return n.meter.report();
    };
    // The limiter takes some loudness away, so each trial measures how much is missing before the file is written.
    double gain = target->first - first.integrated;
    for (int i = 0; i < 6; ++i) { const double miss = target->first - pass (gain, false).integrated; if (h.progress) h.progress (0.86 + 0.02 * i); if (std::abs (miss) < 0.05) break; gain += juce::jlimit (-3.0, 6.0, miss * 1.3); }
    const auto rep = pass (gain, true);
    w.finish(); return rep;
}
} // namespace yosegi
