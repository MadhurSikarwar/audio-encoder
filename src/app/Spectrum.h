#pragma once
#include "Look.h"
#include "core/Engine.h"

namespace yosegi
{
/** Running spectrum of a tap point in dBFS, with slow decay and a slower peak trace, drawn over a logarithmic axis. */
class LiveSpectrum
{
public:
    void update (const Tap&, bool running); void reset() { std::fill (level.begin(), level.end(), -120.f); peak = level; }
    juce::Path trace (bool peaks, juce::Rectangle<float> area, double sr, double lo, double hi, double floorDb, bool closed) const;
    /** Loudest level between two frequencies. */
    float band (bool peaks, double sr, double from, double to) const;
    static void grid (juce::Graphics&, juce::Rectangle<float>, double lo, double hi);

private:
    static constexpr int N = 4096; FFT fft { N }; std::vector<float> buf = std::vector<float> (N), re = buf, im = buf, level = std::vector<float> (N / 2, -120.f), peak = level; int64 seen = -1;
};
} // namespace yosegi
