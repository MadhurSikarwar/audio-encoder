#pragma once
#include "Analysis.h"
#include "Convert.h"

namespace yosegi
{
/** What a file is like, measured once at its own rate. Nothing here depends on taste; that is what `judge` is for. */
struct Inspection
{
    juce::File file; String hash; /* of its content, to notice when it changes */ MediaInfo info; int64 bytes = 0, frames = 0; LoudnessReport loudness; Source sound; // every channel, as floats
    std::vector<double> offset, top, middle; /* of each channel its mean where there is sound, its highest level, and what lies halfway between the levels where it ends or was cut off */ int64 clipped = 0; /* samples */ std::vector<Stretch> flat; // tops that were cut off
    static constexpr double blockSeconds = 0.01; std::vector<float> peak; /* highest level in each block */ int64 start = 0, end = 0; /* where there is sound */ double correlation = 1; bool twins = false; // both channels hold the same
    std::optional<std::vector<Stretch>> clicks; /* found separately, because it takes longer */ std::shared_ptr<Temps> files; int rate() const { return info.sampleRate; } double seconds (int64 f) const { return (double) f / std::max (1, info.sampleRate); }
};
Inspection inspect (const juce::File&, const Job&);
/** Clicks and crackle in up to two channels. */
std::vector<Stretch> findClicks (const Source&, int rate, const Job&);

/** A number of things with a comma at every thousand, and a level in dB that is never minus zero. */
String grouped (int64); String decibels (double);
/** One thing worth knowing, and where it can be heard. */
struct Finding { enum Kind { silent, clipping, peaks, clicks, offset, deadChannel, opposed, emptyStart, emptyEnd, twins } kind; bool serious = false; String title, detail, fix; /* what repairing does, or empty */ std::vector<Stretch> places; };
std::vector<Finding> judge (const Inspection&, double ceilingDb);

/** Which findings to repair, and with what. */
struct Treatment
{
    bool clipping = false, clicks = false, offset = false, start = false, end = false, peaks = false, fill = false /* one channel on both sides */, flip = false; /* one channel upside down */
    double ceiling = -1, before = -INFINITY; /* true peak as it was */ std::array<double, 2> shift {}, middle {}; int64 from = 0, to = 0; int good = 0; bool any() const { return clipping || clicks || offset || start || end || peaks || fill || flip; }
};
/** The measured side of a treatment, with everything still switched off. */
Treatment treatmentFor (const Inspection&, double ceilingDb); void choose (Treatment&, Finding::Kind, bool on); bool chosen (const Treatment&, Finding::Kind);
/** Applies it to mono or stereo sound. Nothing gets louder than it was, or than the ceiling. Without `cut`, the length stays, so that both versions can be compared at the same place. */
Source treat (const Source&, int rate, const Treatment&, bool cut, Temps&, const Job&);
/** The same file as it would be after a treatment, measured again. Its length stays, so that both can be compared at the same place. */
Inspection treated (const Inspection&, const Treatment&, const Job&);
/** The sound as the sound card can play it: in stereo at most and at this rate. */
Source playable (const Inspection&, int rate, const Job&);
/** Saves a repaired copy with its tags and artwork. The original is never touched, and a file that has changed since it was inspected is refused. */
Converted repair (const Inspection&, const Treatment&, const juce::File& to, bool replace, const Job&);
} // namespace yosegi
