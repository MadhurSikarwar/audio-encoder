#include "Filters.h"

namespace yosegi
{
static void push (Sections& s, double b0, double b1, double b2, double a0, double a1, double a2)
{
    auto* c = s.c.data() + 5 * s.count++; c[0] = b0 / a0; c[1] = b1 / a0; c[2] = b2 / a0; c[3] = a1 / a0; c[4] = a2 / a0;
}

/** Fourth-order Butterworth band-pass or band-stop from a second-order prototype. */
static Sections butterBand (bool stop, double f0, double q, double sr)
{
    // Pre-warping the band edges makes the -3 dB points land where they were asked for.
    const double half = std::asinh (1 / (2 * q)) / std::log (2.0), f1 = f0 * std::pow (2, -half), f2 = std::min (f0 * std::pow (2, half), sr * 0.499);
    const double w1 = std::tan (pi * f1 / sr), w2 = std::tan (pi * f2 / sr), bw = w2 - w1, w0 = w1 * w2, h = std::sqrt (0.5);
    const double br = -bw * h, bi = bw * (stop ? -h : h), dr = br * br - bi * bi - 4 * w0, di = 2 * br * bi, mag = std::hypot (dr, di);
    const double sr1 = std::sqrt ((mag + dr) / 2), si1 = (di < 0 ? -1 : 1) * std::sqrt ((mag - dr) / 2);
    Sections s;
    for (int sign : { 1, -1 })
    {
        const double re = (br + sign * sr1) / 2, im = (bi + sign * si1) / 2, A = -2 * re, B = re * re + im * im, a0 = 1 + A + B, a1 = 2 * (B - 1), a2 = 1 - A + B;
        if (stop) push (s, 1 + w0, 2 * (w0 - 1), 1 + w0, a0, a1, a2); else push (s, bw, 0, -bw, a0, a1, a2);
    }
    return s;
}

Sections designBand (BandType type, double freq, double gain, double q, int slope, double sr)
{
    const double f = juce::jlimit (5.0, sr * 0.49, freq), w = 2 * pi * f / sr, cs = std::cos (w), sn = std::sin (w), A = std::pow (10.0, gain / 40);
    q = std::max (0.05, q); const double al = sn / (2 * q);
    Sections s;
    switch (type)
    {
        case BandType::bell: push (s, 1 + al * A, -2 * cs, 1 - al * A, 1 + al / A, -2 * cs, 1 - al / A); break;
        case BandType::lowShelf: case BandType::highShelf:
        {
            const double r = 2 * std::sqrt (A) * al, h = type == BandType::highShelf ? -1 : 1;
            push (s, A * (A + 1 - h * (A - 1) * cs + r), h * 2 * A * (A - 1 - h * (A + 1) * cs), A * (A + 1 - h * (A - 1) * cs - r), A + 1 + h * (A - 1) * cs + r, h * -2 * (A - 1 + h * (A + 1) * cs), A + 1 + h * (A - 1) * cs - r);
            break;
        }
        case BandType::highPass: case BandType::lowPass:
        {
            const bool hp = type == BandType::highPass;
            auto pass = [&] (double qq) { const double a = sn / (2 * qq), k = hp ? 1 + cs : 1 - cs; push (s, k / 2, hp ? -k : k, k / 2, 1 + a, -2 * cs, 1 - a); };
            if (slope <= 12) pass (q);
            else if (slope <= 24) for (double qq : { 0.541196100146197, 1.306562964876377 }) pass (qq);
            else for (double qq : { 0.509795579104159, 0.601344886935045, 0.899976223136416, 2.562915447741505 }) pass (qq);
            break;
        }
        case BandType::bandPass: return butterBand (false, f, q, sr);
        case BandType::bandStop: return butterBand (true, f, q, sr);
        case BandType::notch: push (s, 1, -2 * cs, 1, 1 + al, -2 * cs, 1 - al); break;
    }
    return s;
}

double responseDb (const Sections& s, double f, double sr)
{
    const double w = 2 * pi * f / sr, c1 = std::cos (w), s1 = std::sin (w), c2 = std::cos (2 * w), s2 = std::sin (2 * w); double db = 0;
    for (int i = 0; i < s.count; ++i)
    {
        const double* c = s.c.data() + 5 * i;
        const double nr = c[0] + c[1] * c1 + c[2] * c2, ni = c[1] * s1 + c[2] * s2, dr = 1 + c[3] * c1 + c[4] * c2, di = c[3] * s1 + c[4] * s2;
        db += 10 * std::log10 (std::max (1e-24, nr * nr + ni * ni) / (dr * dr + di * di));
    }
    return db;
}
} // namespace yosegi
