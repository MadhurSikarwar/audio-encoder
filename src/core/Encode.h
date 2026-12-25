#pragma once
#include "Loudness.h"
#include "Media.h"

namespace yosegi
{
struct FormatSpec { const char* key; const char* label; const char* ext; std::vector<int> rates, depths; bool lossy; };
const std::vector<FormatSpec>& formats();
const FormatSpec& format (const String& key);
int maxBitrate (const ExportSettings&);
/** True for a size like 1920x1080 that a video can have. */
bool validVideoSize (const String&);
/** Changes settings a format cannot store to the nearest it can. */
ExportSettings fitted (ExportSettings, int projectRate);
/** Bytes, or nothing when the encoder decides and no honest figure exists. */
std::optional<double> estimateSize (const ExportSettings&, double seconds);

struct Encoded { juce::File file; int64 bytes = 0, clipped = 0, art = 0; /* bytes the artwork takes */ MediaInfo info; };
/** A file to be written. What is there may only be replaced when it was there as somebody agreed to that. */
struct Target { juce::File file; bool replace = false; };
/** Moves a finished file to its place. Throws when something is there that may not be replaced. */
void putInPlace (const juce::File& part, const juce::File& target, bool replace);
/** Encodes cached PCM once, straight from floating point. A file that is there already is an error, unless it may be replaced. That happens only once the new one is whole. */
Encoded encode (const Source&, int rate, const ExportSettings&, const juce::File& target, const Job&, bool replace = false);
/** Copies the sound of a file as it is, with the tags and cover from the settings. */
Encoded copySound (const juce::File& from, const MediaInfo&, const ExportSettings&, const juce::File& target, const Job&, bool replace = false);
/** Encodes a file with more than two channels straight from that file, because everything else here works on stereo. Every channel keeps its place. A format without that place is refused, and one that knows only larger arrangements gets silent channels in addition. */
Encoded encodeSurround (const juce::File& from, const MediaInfo&, const ExportSettings&, const juce::File& target, const Job&, bool replace = false);
/** Turns a picture into a JPEG of at most 1600 pixels. One that already is such a JPEG is copied. */
void coverJpeg (const juce::File& picture, const juce::File& jpg, const Job&);
/** Reads a finished file back and measures it, so that what is reported is what a listener gets. */
LoudnessReport measureFile (const juce::File&, const Job&);
/** A finished file with what was measured in it. */
struct Checked { Encoded made; std::optional<LoudnessReport> loudness; double limiter = 0, down = 0; /* where the limiter had to be set, in dBTP, and how much quieter than asked for everything had to be */ bool lowered = false, over = false; String note (double ceiling) const; };
/** Makes a file whose true peak keeps to a ceiling when it is played. A change of the sample rate and lossy encoders bring back some of what a limiter took away. So the finished file is measured, and made again with the limiter set lower, up to three times. If that is not enough, the last time everything is turned down by what is missing. `make` gets the ceiling for the limiter, and how far below the loudness target to stay. */
Checked underCeiling (double ceiling, const std::function<Encoded (double limiter, double down, const Job&)>& make, const Job&);
} // namespace yosegi
