#include "FxParts.h"
#include "Filters.h"

namespace yosegi
{
namespace
{
/** The passive tone control of a tube amplifier, from its resistors and capacitors. The three knobs influence each other as they do in the circuit. */
struct ToneStack
{
    double b[4] {}, a[4] {}, z[2][3] {};
    void set (bool british, double t, double m, double l, double sr)
    {
        l = std::exp ((l - 1) * 3.4); const double R1 = british ? 220e3 : 250e3, R2 = 1e6, R3 = 25e3, R4 = british ? 33e3 : 56e3, C1 = british ? 470e-12 : 250e-12, C2 = british ? 22e-9 : 20e-9, C3 = C2, c = 2 * sr;
        const double b1 = t * C1 * R1 + m * C3 * R3 + l * (C1 * R2 + C2 * R2) + (C1 * R3 + C2 * R3);
        const double b2 = t * (C1 * C2 * R1 * R4 + C1 * C3 * R1 * R4) - m * m * (C1 * C3 * R3 * R3 + C2 * C3 * R3 * R3) + m * (C1 * C3 * R1 * R3 + C1 * C3 * R3 * R3 + C2 * C3 * R3 * R3) + l * (C1 * C2 * R1 * R2 + C1 * C2 * R2 * R4 + C1 * C3 * R2 * R4) + l * m * (C1 * C3 * R2 * R3 + C2 * C3 * R2 * R3) + (C1 * C2 * R1 * R3 + C1 * C2 * R3 * R4 + C1 * C3 * R3 * R4);
        const double q = C1 * C2 * C3, b3 = l * m * q * (R1 * R2 * R3 + R2 * R3 * R4) - m * m * q * (R1 * R3 * R3 + R3 * R3 * R4) + m * q * (R1 * R3 * R3 + R3 * R3 * R4) + t * q * R1 * R3 * R4 - t * m * q * R1 * R3 * R4 + t * l * q * R1 * R2 * R4;
        const double a1 = (C1 * R1 + C1 * R3 + C2 * R3 + C2 * R4 + C3 * R4) + m * C3 * R3 + l * (C1 * R2 + C2 * R2);
        const double a2 = m * (C1 * C3 * R1 * R3 - C2 * C3 * R3 * R4 + C1 * C3 * R3 * R3 + C2 * C3 * R3 * R3) + l * m * (C1 * C3 * R2 * R3 + C2 * C3 * R2 * R3) - m * m * (C1 * C3 * R3 * R3 + C2 * C3 * R3 * R3) + l * (C1 * C2 * R2 * R4 + C1 * C2 * R1 * R2 + C1 * C3 * R2 * R4 + C2 * C3 * R2 * R4) + (C1 * C2 * R1 * R4 + C1 * C3 * R1 * R4 + C1 * C2 * R3 * R4 + C1 * C2 * R1 * R3 + C1 * C3 * R3 * R4 + C2 * C3 * R3 * R4);
        const double a3 = l * m * q * (R1 * R2 * R3 + R2 * R3 * R4) - m * m * q * (R1 * R3 * R3 + R3 * R3 * R4) + m * q * (R3 * R3 * R4 + R1 * R3 * R3 - R1 * R3 * R4) + l * q * R1 * R2 * R4 + q * R1 * R3 * R4;
        const double c2 = c * c, c3 = c2 * c, A0 = -1 - a1 * c - a2 * c2 - a3 * c3; const double B[] { -b1 * c - b2 * c2 - b3 * c3, -b1 * c + b2 * c2 + 3 * b3 * c3, b1 * c + b2 * c2 - 3 * b3 * c3, b1 * c - b2 * c2 + b3 * c3 }, A[] { A0, -3 - a1 * c + a2 * c2 + 3 * a3 * c3, -3 + a1 * c + a2 * c2 - 3 * a3 * c3, -1 + a1 * c - a2 * c2 + a3 * c3 }; for (int i = 0; i < 4; ++i) { b[i] = B[i] / A0; a[i] = A[i] / A0; }
    }
    void reset() { for (auto& c : z) for (auto& v : c) v = 0; }
    double tick (double x, int ch) { auto* s = z[ch]; const double y = b[0] * x + s[0]; s[0] = b[1] * x - a[1] * y + s[1]; s[1] = b[2] * x - a[2] * y + s[2]; s[2] = b[3] * x - a[3] * y; return y; }
};

/** Preamp, tone control, power amp and loudspeaker. Everything that distorts runs at four times the rate. */
class Amp final : public Processor
{
public:
    explicit Amp (double r) : sr (r)
    {
        double sum = 0; for (int i = 0; i < taps; ++i) { const double x = (i - half) / 4.0 * 0.92, u = (double) (i - half) / (half + 1); fir[(size_t) i] = (x == 0 ? 1 : std::sin (pi * x) / (pi * x)) * bessel0 (8 * std::sqrt (1 - u * u)); sum += fir[(size_t) i]; } for (auto& v : fir) v /= sum;
    }
    int latency() const override { return 32; }
    void update (const FxParams& x) override
    {
        const auto& p = x.p; model = juce::jlimit (0, 3, juce::roundToInt (p[0])); static const double least[] { 0, 10, 20, 2 }, most[] { 26, 44, 62, 34 }; const double db = least[model] + (most[model] - least[model]) * p[1] / 10; drive.target = dbToGain (db); makeup = 2 * dbToGain (-9 + 10 * std::log10 (1 + std::pow (10.0, (13 - db) / 10))); /* measured: the tubes give no more level once they are full */ stages = model == 2 ? 3 : 2; const double os = sr * 4;
        tone.set (model == 1 || model == 2, p[4] / 10, p[3] / 10, p[2] / 10, os); auto set = [] (Biquad& b, const Sections& s, int i = 0) { b.set (s.c.data() + 5 * i); }; set (tight, designBand (BandType::highPass, model == 3 ? 25 : model == 2 ? 110 : 60, 0, 0.707, 12, os)); for (auto& c : couple) set (c, designBand (BandType::highPass, model == 3 ? 12 : 30, 0, 0.707, 12, os)); for (auto& c : dull) set (c, designBand (BandType::lowPass, model == 2 ? 9000 : 13000, 0, 0.707, 12, os)); set (presence, designBand (BandType::highShelf, 2800, (p[5] - 5) * 1.6, 0.7, 12, sr));
        cab = juce::jlimit (0, 4, juce::roundToInt (p[6])); if (cab == 0) { level.target = dbToGain (p[8]); return; }
        // Size sets the resonance and how low it reaches; the microphone hears more top end the nearer it is to the middle of the cone.
        struct Box { double low, bump, boost, scoop, bite, top; }; static const Box box[] { {}, { 95, 135, 3.5, -2.5, 2600, 4600 }, { 80, 118, 4.0, -3.0, 2900, 4800 }, { 70, 105, 5.0, -4.0, 3200, 4500 }, { 42, 75, 4.0, -2.0, 1900, 3600 } }; const auto& q = box[cab]; const double mic = p[7] / 100, fs = std::min (sr * 0.45, q.top * (0.75 + 0.6 * mic));
        set (speaker[0], designBand (BandType::highPass, q.low, 0, 0.9, 12, sr)); set (speaker[1], designBand (BandType::bell, q.bump, q.boost, 1.3, 12, sr)); set (speaker[2], designBand (BandType::bell, 420, q.scoop, 0.8, 12, sr)); set (speaker[3], designBand (BandType::bell, q.bite, 2 + 5 * mic, 1.4, 12, sr)); const auto lp = designBand (BandType::lowPass, fs, 0, 0.707, 48, sr); for (int i = 0; i < 4; ++i) set (speaker[(size_t) (4 + i)], lp, i); level.target = dbToGain (p[8]);
    }
    void reset() override { for (auto& c : ch) c = {}; tone.reset(); for (auto* b : { &tight, &presence }) b->reset(); for (auto& b : couple) b.reset(); for (auto& b : dull) b.reset(); for (auto& b : speaker) b.reset(); drive.snap(); level.snap(); }
    void process (float* L, float* R, int n, const float*, const float*) override
    {
        const double dd = drive.step (n, sr); double g = drive.cur; float* io[] { L, R };
        for (int i = 0; i < n; ++i)
        {
            g += dd; const double each = std::pow (g, 1.0 / stages);
            for (int c = 0; c < 2; ++c)
            {
                auto& s = ch[(size_t) c]; s.up[(size_t) s.u] = s.up[(size_t) (s.u + upLen)] = io[c][i]; const double* in = s.up.data() + s.u + upLen; s.u = (s.u + 1) % upLen; double y = 0;
                for (int ph = 0; ph < 4; ++ph)
                {
                    double v = 0; for (int k = 0, t = ph; t < taps; ++k, t += 4) v += fir[(size_t) t] * in[-k]; v *= 4;
                    v = c ? tight.right (v) : tight.left (v); for (int k = 0; k < stages; ++k) { v = triode (v * each * 1.6); auto &hp = couple[(size_t) k], &lp = dull[(size_t) k]; v = c ? lp.right (hp.right (v)) : lp.left (hp.left (v)); } v = std::tanh (tone.tick (v, c) * 2.6);
                    s.down[(size_t) s.d] = s.down[(size_t) (s.d + taps)] = v; const double* newest = s.down.data() + s.d + taps; s.d = (s.d + 1) % taps; if (ph == 0) for (int k = 0; k < taps; ++k) y += fir[(size_t) k] * newest[-k];
                }
                y = c ? presence.right (y) : presence.left (y); if (cab) for (auto& b : speaker) y = c ? b.right (y) : b.left (y); io[c][i] = (float) (y * makeup * 0.5);
            }
        }
        drive.finish (dd, g); const double d = level.step (n, sr); double v = level.cur; for (int i = 0; i < n; ++i) { v += d; L[i] = (float) (L[i] * v); R[i] = (float) (R[i] * v); } level.finish (d, v);
    }

private:
    /** A tube stage gives way early on one side and holds on longer on the other, which adds even harmonics. */
    static double triode (double x) { return x >= 0 ? std::tanh (x) : x > -1.5 ? x / (1 - x * 0.35) : -1.5 / 1.525 + (std::tanh ((x + 1.5) * 0.43)) * 0.35; }
    static constexpr int half = 64, taps = 2 * half + 1, upLen = 33; struct Ch { std::array<double, upLen * 2> up {}; std::array<double, taps * 2> down {}; int u = 0, d = 0; };
    double sr, makeup = 1; int model = 0, stages = 2, cab = 1; std::array<double, taps> fir {}; std::array<Ch, 2> ch; ToneStack tone; Biquad tight, presence; std::array<Biquad, 3> couple, dull; std::array<Biquad, 8> speaker; Smooth drive { 1 }, level { 1 };
};
} // namespace

std::unique_ptr<Processor> makeAmp (double sr) { return std::make_unique<Amp> (sr); }
} // namespace yosegi
