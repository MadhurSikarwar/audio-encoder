#pragma once
#include "Pcm.h"

namespace yosegi
{
/** Progress and cancellation for long work, checked from inside loops. */
struct Job
{
    std::function<void (double, const String&)> progress; std::function<bool()> cancelled;
    void update (double p, const String& what = {}) const { check(); if (progress) progress (juce::jlimit (0.0, 1.0, p), what); }
    void check() const; // throws Cancelled
};

/** Folders for data that can be rebuilt, and for settings. */
struct Folders
{
    static juce::File home(); // %USERPROFILE%\.yosegi, or YOSEGI_HOME
    static juce::File cache (const char* kind) { auto f = home().getChildFile ("cache").getChildFile (kind); f.createDirectory(); return f; }
};

/** Writes a file so that the old one stays whole until the new one is complete and on the disk. The version before can be kept in `backup`. */
bool writeSafely (const juce::File& target, const String& text, const juce::File& backup = {}, int tries = 5);

/** Finds ffmpeg or ffprobe next to the app, then on PATH. */
String toolPath (const String& name);
/** Runs a program without a window and returns its output. Throws with the program's own message on failure. */
String runTool (const juce::StringArray& args, const Job&, const std::function<void (const String& line)>& onLine = {});

bool isMediaFile (const juce::File&);
struct Probe { MediaInfo info; bool video = false; };
Probe probe (const juce::File&);

/** Decodes any audio or video file to cached PCM at the project rate; the same content is decoded only once. */
Media importMedia (const juce::File&, int rate, const Job&);
/** Copies the audio stream out of a file without decoding it. */
juce::File extractOriginal (const juce::File& from, const juce::File& folder, const Job&);
/** True when the cache file of a source is still there. */
bool present (const Source&);
/** Stable name for a cache entry built from its inputs. */
String cacheKey (const String& inputs);
} // namespace yosegi
