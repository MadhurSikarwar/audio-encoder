#pragma once
#include "Media.h"

/** The sounds that are kept so that nothing has to be decoded or edited twice. Beside each of them lies a list, "name.json", with the SHA-256 of
    its bytes and of everything it was made from. A sound counts only if both are right. So one with a wrong bit, one that was cut off, one that
    was made from another recording, and one that a program was still writing when it ended are all noticed, and made again. */
namespace yosegi
{
/** SHA-256 in 64 digits. What was read once in this run is not read again while the size and the time of the file stay the same. */
String fingerprint (const juce::File&, const Job&);
String fingerprint (const String& text);

struct CachedSound
{
    enum State { good, missing, unlisted /* from before there were lists */, damaged } state = missing;
    String made; /* what the list says it was made from, as a fingerprint */ int64 frames = 0; bool legacy = false;
};
/** What is known about a sound in the cache. Reads all of it the first time. */
CachedSound lookAtCached (const juce::File&, int channels, const Job&);
/** Puts a finished sound in its place, with its list. Throws when the one that is there is in use. */
void publishCached (const juce::File& part, const juce::File& to, int channels, const String& made, const String& about, const Job&, bool legacy = false);
/** The sound that `recipe` stands for, from the folder for that kind. `recipe` has to say everything that decides how it sounds, beginning with the version of what makes it. `make` writes it to the file it is given.
    When several want the same one at the same time, in this program or in others, one makes it and the others wait. */
Source cachedSound (const char* kind, const String& recipe, int channels, int64 frames, const std::function<void (const juce::File&)>& make, const Job&);
/** Moves a folder out of the way before deleting it, so that nobody finds half of it. Leaves one alone that is in use, and returns false. */
bool dropFolder (const juce::File&);
/** Deletes the stems and edited clips that were used longest ago until the rest fits. This is a goal, not a wall: what was used in the last twelve hours, what is open in any program, and what is in `keep` stays, even if that is more. What was decoded from recordings stays as well, because a recording may lie on a disk that is not connected. */
void trimCache (int64 mostBytes, const std::set<String>& keep = {});
} // namespace yosegi
