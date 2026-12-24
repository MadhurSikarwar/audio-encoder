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
} // namespace yosegi
