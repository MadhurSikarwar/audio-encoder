#include "Spectrum.h"
#include "core/Spectral.h"

namespace yosegi
{
void LiveSpectrum::update (const Tap& tap, bool running)
{
    static const auto win = makeWindow (Window::hann, N); const auto now = tap.written.load(); const bool fresh = running && now != seen; seen = now;
    if (fresh) { tap.latest (buf.data(), N); for (size_t i = 0; i < N; ++i) { re[i] = buf[i] * win[i]; im[i] = 0; } fft.forward (re.data(), im.data()); }
    for (size_t k = 0; k < N / 2; ++k) { const float v = fresh ? 10 * std::log10 ((re[k] * re[k] + im[k] * im[k]) * (16.f / N / N) + 1e-12f) : -120.f; level[k] = std::max (v, level[k] - 1.2f); peak[k] = std::max (level[k], peak[k] - 0.16f); }
}
float LiveSpectrum::band (bool peaks, double sr, double from, double to) const { const auto& a = peaks ? peak : level; const double b0 = from * N / sr, b1 = to * N / sr; if (b1 - b0 < 1) { const int i = (int) b0; const float t = (float) (b0 - i); return i + 1 < N / 2 ? a[(size_t) i] * (1 - t) + a[(size_t) i + 1] * t : -120.f; } float v = -120; for (int i = (int) b0; i < (int) std::ceil (b1) && i < N / 2; ++i) v = std::max (v, a[(size_t) i]); return v; }
juce::Path LiveSpectrum::trace (bool peaks, juce::Rectangle<float> r, double sr, double lo, double hi, double floorDb, bool closed) const
{
    const auto& a = peaks ? peak : level; juce::Path p; const double k = hi / lo, w = r.getWidth();
    for (int px = 0; px <= (int) w; ++px)
    {
        const double b0 = lo * std::pow (k, px / w) * N / sr, b1 = lo * std::pow (k, (px + 1) / w) * N / sr; float v = -120; if (b1 - b0 < 1) { const int i = (int) b0; const float t = (float) (b0 - i); if (i + 1 < N / 2) v = a[(size_t) i] * (1 - t) + a[(size_t) i + 1] * t; } else for (int i = (int) b0; i < (int) std::ceil (b1) && i < N / 2; ++i) v = std::max (v, a[(size_t) i]);
        const float y = r.getY() + juce::jlimit (-2.f, r.getHeight() + 2, (float) (v / floorDb) * r.getHeight()); if (px) p.lineTo (r.getX() + (float) px, y); else p.startNewSubPath (r.getX(), y);
    }
    if (closed) { p.lineTo (r.getRight(), r.getBottom() + 2); p.lineTo (r.getX(), r.getBottom() + 2); p.closeSubPath(); } return p;
}
void LiveSpectrum::grid (juce::Graphics& g, juce::Rectangle<float> r, double lo, double hi)
{
    g.setFont (ui::type (11)); for (int hz : { 50, 100, 200, 500, 1000, 2000, 5000, 10000 }) { const float x = r.getX() + (float) (std::log (hz / lo) / std::log (hi / lo)) * r.getWidth(); g.setColour (ui::col::line.withAlpha (0.6f)); g.fillRect (x, r.getY(), 1.f, r.getHeight()); g.setColour (ui::col::dim); g.drawText (hz >= 1000 ? String (hz / 1000) + "k" : String (hz), (int) x + 3, (int) r.getBottom() - 15, 30, 14, juce::Justification::centredLeft); }
}
} // namespace yosegi
