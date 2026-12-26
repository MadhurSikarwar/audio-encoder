#pragma once
#include "Media.h"

/** The sounds that are kept so that nothing has to be decoded or edited twice. Beside each of them lies a list, "name.json", with the SHA-256 of
    its bytes and of everything it was made from. A sound counts only if both are right. So one with a wrong bit, one that was cut off, one that
    was made from another recording, and one that a program was still writing when it ended are all noticed, and made again. */
namespace yosegi
{
/** SHA-256 in 64 digits. What was read once in this run is not read again while Windows says that nothing was changed (FileState), unless it is `afresh`. */
String fingerprint (const juce::File&, const Job&, bool afresh = false);
String fingerprint (const String& text);

struct CachedSound
{
    enum State { good, missing, unlisted /* from before there were lists */, damaged } state = missing;
    String made; /* what the list says it was made from, as a fingerprint */ int64 frames = 0; bool legacy = false; String from; /* the recording it was decoded from, where that is known */
};
/** What is known about a sound in the cache. Reads all of it the first time. */
CachedSound lookAtCached (const juce::File&, int channels, const Job&, bool afresh = false);
/** Puts a finished sound in its place, with its list. Throws when the one that is there is in use. */
void publishCached (const juce::File& part, const juce::File& to, int channels, const String& made, const String& about, const Job&, bool legacy = false, const String& from = {});
/** Remembers where the recording is that a sound was decoded from. */
void noteOrigin (const juce::File&, const String& from);
/** The sound that `recipe` stands for, from the folder for that kind. `recipe` has to say everything that decides how it sounds, beginning with the version of what makes it. `make` writes it to the file it is given.
    When several want the same one at the same time, in this program or in others, one makes it and the others wait. */
Source cachedSound (const char* kind, const String& recipe, int channels, int64 frames, const std::function<void (const juce::File&)>& make, const Job&);
/** Moves a folder out of the way before deleting it, so that nobody finds half of it. Leaves one alone that is in use, and returns false. */
bool dropFolder (const juce::File&);
/** Deletes the stems and edited clips that were used longest ago until the rest fits. This is a goal, not a wall: what was used in the last twelve hours, what is open in any program, and what is in `keep` stays, even if that is more. What was decoded from recordings stays as well, because a recording may lie on a disk that is not connected. */
void trimCache (int64 mostBytes, const std::set<String>& keep = {});

/** How much the cache holds. Decoded recordings do not count against the size that somebody chose, because Yosegi may not be able to make them again. */
struct CacheSize { int64 decoded = 0, made = 0; int recordings = 0, others = 0; }; CacheSize cacheSize();
/** What a look at everything in the cache has found. `lost` are damaged copies of recordings that are not where they were. They stay, because what is left of them is all there is. */
struct CacheCheck { int whole = 0, mended = 0, dropped = 0, unlisted = 0, busy = 0; juce::StringArray lost; };
/** Reads every sound in the cache again and compares it with its list. A damaged one is decoded again if its recording is still the same, and dropped if Yosegi makes it when it is needed. What is open stays as it is. */
CacheCheck checkCache (const Job&);
/** Deletes what was decoded from recordings that are still where they were and still the same, except for what is open or in `keep`. Returns the bytes that are free now. */
int64 dropDecoded (const std::set<String>& keep, const Job&);
} // namespace yosegi
