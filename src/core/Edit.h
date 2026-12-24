#pragma once
#include "Model.h"

/** Edits that only need the project, so they can be tested without a window. */
namespace yosegi
{
/** Cuts a clip in two and returns the right half. Fades stay at the outer edges. Empty when `at` is not inside the clip. */
std::optional<Clip> splitClip (Clip&, int64 at);

/** The clips of a track as they are heard. With crossfades on, two clips that overlap at their ends fade into each other.
    A clip that lies inside another is layered on top of it and keeps its own fades. */
std::vector<Clip> playedClips (const Track&, bool crossfade);

/** The clip showing another of its takes. `from` and `to` are the lengths of the rendered sources of the old and new take. */
Clip withTake (const Clip&, int index, const Source& wet, const Source& dry);

/** Audio that has just been recorded. `start` is the timeline frame of its first sample. */
struct Recorded { String trackId; Media media; int64 start = 0; int64 punchIn = 0, punchOut = 0, loopStart = 0, loopEnd = 0; int sampleRate = 48000; };
/** Puts a recording on its track and returns the id of its clip. Passes of a loop become takes. What was there before is replaced,
    and kept as a take when it covered the same stretch. */
String placeRecording (Project&, const Recorded&);

/** Removes clips and moves what follows on the same tracks to the left, closing the gaps. */
void removeAndClose (Project&, const std::vector<String>& clipIds);

/** Takes a stretch of time out of every track, with its markers and automation, and joins what is left. */
void cutTime (Project&, int64 start, int64 end);

/** Pushes everything from `at` on to the right by `length` frames. */
void insertTime (Project&, int64 at, int64 length);
} // namespace yosegi
