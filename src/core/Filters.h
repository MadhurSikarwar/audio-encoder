#pragma once
#include "Dsp.h"
#include "Model.h"

namespace yosegi
{
/** Biquad sections for one EQ band, five coefficients each. */
struct Sections { std::array<double, 20> c {}; int count = 0; };
Sections designBand (BandType, double freq, double gain, double q, int slope, double sr);
inline Sections designBand (const Band& b, double sr) { return designBand (b.type, b.freq, b.gain, b.q, b.slope, sr); }
/** Response in dB at a frequency. */
double responseDb (const Sections&, double freq, double sr);
} // namespace yosegi
