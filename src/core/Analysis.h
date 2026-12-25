#pragma once
#include "Media.h"

namespace yosegi
{
struct Alignment { int64 offset = 0; double confidence = 0; bool byWaveform = false; };
struct Span { Source source; int64 start = 0, end = 0; };
/** Frames to add to the target's position so that it lines up with the reference. Recordings that share sound match to the sample; others match by rhythm. */
Alignment align (const Span& reference, const Span& target, int rate, const Job&);

struct Beats { double bpm = 0; std::vector<int64> frames; };
Beats findBeats (const Span&, int rate, const Job&);

/** What a recording does over time, measured once, so that settings for cutting it can be tried out instantly. Frames count from the start of the span. */
struct SoundMap
{
    int rate = 48000; int64 frames = 0; std::vector<float> level; /* peak in dB, every two milliseconds */ int hop = 96;
    struct Stroke { int64 frame; float strength; float rise = 0; /* how many dB louder it gets, on average over all pitches */ }; std::vector<Stroke> strokes; bool complete = false; // every possible beginning of a sound, weak ones included, once they have been looked for
};
/** Looking for strokes takes much longer than following the level, and finding silence does not need them. Memory stays small however long the recording is. */
SoundMap mapSound (const Span&, int rate, const Job&, bool strokes = true);
using Stretch = std::pair<int64, int64>;
/** Where there is sound above a level. Gaps shorter than `gap` seconds are bridged, and a little is kept on both sides. */
std::vector<Stretch> soundIn (const SoundMap&, double thresholdDb, double gap, double before, double after);
/** Beginnings of strokes, syllables and notes. Sensitivity runs from 0 to 100. */
std::vector<int64> strokesIn (const SoundMap&, double sensitivity, double shortest);
} // namespace yosegi
