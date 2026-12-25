#pragma once
#include "Encode.h"

namespace yosegi
{
/** How files are converted one by one, without a project. */
struct ConvertSettings
{
    enum Keep { keep, change, drop };
    ExportSettings sound;            // 0 as the rate, depth or channels stands for those of the file
    Keep tags = keep, cover = keep;  // changed ones come from `sound`, and tags that are empty there stay as they were
    bool copy = true;                // leaves the sound untouched where nothing about it would change
    double megabytes = 0;            // the most a compressed file may take, or 0
    std::function<Source (const Source&, int rate, Temps&, const Job&)> treat; // changes the decoded sound, in stereo at most, before anything else happens to it
};
/** The settings for one file, with its own rate, depth and channels filled in where they are to stay. */
ExportSettings settingsFor (const ConvertSettings&, const MediaInfo&);
/** True when the sound already is what is asked for. Compressed sound counts as such unless it takes clearly more than the chosen bitrate, or nobody knows how much it takes. */
bool canCopy (const ConvertSettings&, const MediaInfo&);
/** The highest bitrate in kbps at which this much sound fits into so many bytes. Nothing when even the lowest is too much. */
std::optional<int> bitrateFor (const ExportSettings&, double seconds, double bytes);

/** The same sound at another level. Nothing else about it changes, which a limiter could not promise. */
Source turned (const Source&, double db, Temps&, const Job&);

/** A finished file and what it measures when it is read back. */
struct Converted { juce::File file; int64 bytes = 0, clipped = 0; MediaInfo info; std::optional<LoudnessReport> loudness; bool copied = false; String note; };
/** Converts one file. The target appears only when it is complete, and an existing file is replaced only if `replace` says so. `spare` takes that back while the work goes on. */
Converted convert (const juce::File& from, const ConvertSettings&, const juce::File& to, bool replace, const Job&, const std::atomic<bool>* spare = nullptr);
} // namespace yosegi
