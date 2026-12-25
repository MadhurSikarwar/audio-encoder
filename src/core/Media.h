#pragma once
#include "Pcm.h"

namespace yosegi
{
/** Progress, pausing and cancellation for long work, checked from inside loops. */
struct Job
{
    std::function<void (double, const String&)> progress; std::function<bool()> cancelled, paused;
    void update (double p, const String& what = {}) const { check(); if (progress) progress (juce::jlimit (0.0, 1.0, p), what); }
    void check() const; // waits while paused, and throws Cancelled
    /** The same job for one step of it, which moves the progress from `lo` to `hi`. */
    Job part (double lo, double hi, const String& what = {}) const;
};

/** Folders for data that can be rebuilt, and for settings. */
struct Folders
{
    static juce::File home(); // %USERPROFILE%\.yosegi, or YOSEGI_HOME
    static juce::File cache (const char* kind) { auto f = home().getChildFile ("cache").getChildFile (kind); f.createDirectory(); return f; }
};

/** Files that are gone once the work is over, however it ends. */
struct Temps
{
    const String id = newId(); std::vector<juce::File> files; juce::File add (const juce::File& f) { files.push_back (f); return f; }
    juce::File operator() (const char* ext) { return add (Folders::cache ("bounces").getChildFile (id + ext)); } ~Temps() { for (auto& f : files) f.deleteFile(); }
};

/** Writes a file so that the old one stays whole until the new one is complete and on the disk. The version before can be kept in `backup`. */
bool writeSafely (const juce::File& target, const String& text, const juce::File& backup = {}, int tries = 5);

/** Finds ffmpeg or ffprobe next to the app, then on PATH. */
String toolPath (const String& name);
/** Runs a program without a window and returns its output. Throws with the program's own message on failure. */
String runTool (const juce::StringArray& args, const Job&, const std::function<void (const String& line)>& onLine = {});

bool isMediaFile (const juce::File&);
/** What a file holds. Tags leave out what only describes the old file, such as the program that made it. `cover` is the number of the stream with the front cover, or -1. */
struct Probe { MediaInfo info; bool video = false; std::map<String, String> tags; int cover = -1; };
Probe probe (const juce::File&);
/** Where each channel stands, in FFmpeg's names. Files that do not say get the usual arrangement for their number of channels. Empty for one that is not known here. */
juce::StringArray placesOf (const MediaInfo&);
/** Decodes the sound of a file to raw floats, folding more than two channels into two. The usual fold leaves out the low and the height speakers. With `everyone`, each speaker is heard on its own side or on both. */
Source decode (const juce::File&, const MediaInfo&, int rate, const juce::File& to, const Job&, bool everyone = false);

/** Stands for what is in a file, whatever its name and date say. */
String contentHash (const juce::File&, const Job&);
/** Decodes any audio or video file to cached PCM at the project rate; the same content is decoded only once. */
Media importMedia (const juce::File&, int rate, const Job&);
/** Copies the audio stream out of a file without decoding it. */
juce::File extractOriginal (const juce::File& from, const juce::File& folder, const Job&);
/** True when the cache file of a source is still there. */
bool present (const Source&);
/** Stable name for a cache entry built from its inputs. */
String cacheKey (const String& inputs);
} // namespace yosegi
