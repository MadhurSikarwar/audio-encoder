#pragma once
#include "Model.h"
#include <set>

/** Edits that only need the project, so they can be tested without a window. */
namespace yosegi
{
/** Cuts a clip in two and returns the right half. Fades stay at the outer edges. Empty when `at` is not inside the clip. */
std::optional<Clip> splitClip (Clip&, int64 at);

/** The clips of a track as they are heard. With crossfades on, two clips that overlap at their ends fade into each other.
    A clip that lies inside another is layered on top of it and keeps its own fades. */
std::vector<Clip> playedClips (const Track&, bool crossfade);

/** How far a clip is heard beyond its edges, so that a cut in the middle of a sound does not click. The clip itself keeps its level right up to the cut.
    Nothing is added where the sound carries on in the next clip, where a fade already does the work, or where the recording itself begins or ends.
    Where two clips meet, one takes over from the other within a shared stretch, and their gains add up to one, so a join is never louder than what it joins.
    That stretch lies before the join when it can, which keeps the attack of the second clip whole. `in` and `out` say how much of it lies inside a clip. */
struct Lips { int before = 0, after = 0, in = 0, out = 0; };
/** Level at a frame counted from the start of a clip, for its beginning and for its end. */
double lipIn (const Lips&, int64 frame);
double lipOut (const Lips&, int64 length, int64 frame);
std::vector<Lips> cutLips (const std::vector<Clip>& played, int length);

/** The frame near `at` where the sound of a clip passes through zero, within `reach` on both sides. Gives `at` when there is none. */
int64 zeroNear (const Clip&, int64 at, int reach);

/** The clip showing another of its takes. `from` and `to` are the lengths of the rendered sources of the old and new take. */
Clip withTake (const Clip&, int index, const Source& wet, const Source& dry);

/** Audio that has just been recorded. `start` is the timeline frame of its first sample. */
struct Recorded { String trackId; Media media; int64 start = 0; int64 punchIn = 0, punchOut = 0, loopStart = 0, loopEnd = 0; int sampleRate = 48000; };
/** Puts a recording on its track and returns the id of its clip. Passes of a loop become takes. What was there before is replaced,
    and kept as a take when it covered the same stretch. */
String placeRecording (Project&, const Recorded&);

/** A stretch of time on some tracks. With clips named, only those are meant. */
struct Selection { int64 start = 0, end = 0; std::set<String> tracks, clips; bool covers (const String& track, const Clip&) const; };
/** True when there is anything of a clip inside. */
bool touches (const Project&, const Selection&);
/** Cuts out what lies inside and leaves a gap. */
void clearSelection (Project&, const Selection&);
/** Cuts out what lies inside and moves what follows on the same tracks to the left. */
void closeSelection (Project&, const Selection&);
/** Splits at both ends, so that what lies inside can be changed on its own. Returns the pieces in order of time. */
std::vector<String> isolate (Project&, const Selection&);
/** Fades in or out over the selection. Splits only where the selection does not reach the end of its clip. */
void fadeSelection (Project&, const Selection&, bool in);

/** Makes the selection louder or quieter by drawing on the volume lines of its clips, with ramps of a few milliseconds at the ends. */
void changeVolume (Project&, const Selection&, double db, int sampleRate);
/** Highest level in a selection as it is played, before track effects. */
double peakOf (const Project&, const Selection&);

/** Keeps only these stretches of a clip, given in timeline frames. Returns the pieces in order of time. */
std::vector<String> keepOnly (Project&, const String& clipId, const std::vector<std::pair<int64, int64>>&);
/** Splits a clip at several places. Returns the pieces in order of time. */
std::vector<String> splitAt (Project&, const String& clipId, std::vector<int64>);
/** Moves these clips up against each other, on each track in the order in which they are heard. The first one stays. */
void closeUp (Project&, const std::vector<String>& clipIds);

/** Pieces of clips, with starts counted from the beginning of what was copied. */
struct Copied { struct Piece { String track; Clip clip; }; std::vector<Piece> pieces; int64 length = 0; bool empty() const { return pieces.empty(); } };
Copied copySelection (const Project&, const Selection&);
Copied copyClips (const Project&, const std::vector<String>& clipIds);
/** Puts copied pieces down and replaces what was there, or pushes it to the right. Pieces from one track go onto `onto` when it can hold them, the others back to their own tracks. */
std::vector<String> paste (Project&, const Copied&, int64 at, const String& onto, bool makeRoom);
/** The same clip under a new name, for pieces of it and for copies. */
Clip twinOf (const Clip&);
/** Lets copies form groups of their own instead of joining those of the originals, and unlocks them. */
void freeCopies (const std::vector<Clip*>&);

/** These clips, followed by the ones grouped with them. */
std::vector<String> withMates (const Project&, const std::vector<String>& clipIds);
/** Ties clips together, or lets the groups they are in go. */
void groupClips (Project&, const std::vector<String>& clipIds, bool together);
/** Puts locked clips back as they were, wherever a change moved, cut or removed them. Returns whether it had to. */
bool keepLocked (const Project& before, Project& after);

/** Removes clips and leaves their places empty. */
void removeClips (Project&, const std::vector<String>& clipIds);

/** Removes clips and moves what follows on the same tracks to the left, closing the gaps. */
void removeAndClose (Project&, const std::vector<String>& clipIds);

/** Takes a stretch of time out of every track, with its markers and automation, and joins what is left. */
void cutTime (Project&, int64 start, int64 end);

/** Pushes everything from `at` on to the right by `length` frames. */
void insertTime (Project&, int64 at, int64 length);
} // namespace yosegi
