#pragma once
#include "Loudness.h"
#include "Media.h"

namespace yosegi
{
struct FormatSpec { const char* key; const char* label; const char* ext; std::vector<int> rates, depths; bool lossy; };
const std::vector<FormatSpec>& formats();
const FormatSpec& format (const String& key);
int maxBitrate (const ExportSettings&);
/** Changes settings a format cannot store to the nearest it can. */
ExportSettings fitted (ExportSettings, int projectRate);
/** Bytes, or nothing when the encoder decides and no honest figure exists. */
std::optional<double> estimateSize (const ExportSettings&, double seconds);

struct Encoded { juce::File file; int64 bytes = 0, clipped = 0; MediaInfo info; };
/** Encodes cached PCM once, straight from floating point. The target is replaced only on success. */
Encoded encode (const Source&, int rate, const ExportSettings&, const juce::File& target, const Job&);
/** Reads a finished file back and measures it, so that what is reported is what a listener gets. */
LoudnessReport measureFile (const juce::File&, const Job&);
} // namespace yosegi
