#pragma once
#include "Juce.h"

namespace yosegi
{
/** A program running without a window, together with every program it starts. Its output can be read as it arrives, and unlike juce::ChildProcess it can be held for a while. No shell is involved. */
class Process
{
public:
    /** The first argument is the full path of the program. It runs in its own folder. */
    explicit Process (const juce::StringArray& args);
    /** Ends the program, and whatever it started, if any of it still runs. */
    ~Process();
    bool started() const { return process != nullptr; }
    /** Waits up to `ms` for output. Returns the bytes read, 0 when there were none in time, and -1 once the program has ended and everything is read. */
    int read (char* to, int size, int ms);
    void hold (bool);
    /** Ends the program with all it started, and waits until they have let go of their files. */
    void kill();
    /** How many programs belong to this one, itself included. */
    int members() const;
    /** Waits for the end. A program that does not come to one counts as failed. */
    juce::uint32 exitCode (int ms);

private:
    void* process = nullptr; void* pipe = nullptr; void* group = nullptr; std::vector<void*> held;
    JUCE_DECLARE_NON_COPYABLE (Process)
};

/** Gives a file its final name, and fails when something with that name is already there. */
bool moveToNew (const juce::File& from, const juce::File& to);
/** Puts a finished file in the place of another in one step, so that there is always a whole one. Tries again while a virus scanner or a cloud folder holds it. Returns 0, or what Windows says is wrong. */
juce::uint32 moveOver (const juce::File& from, const juce::File& to, int tries = 5);
/** Gives a finished file a name that nothing else has: "name.ext", "name (2).ext" and so on. Returns no file when none can be made in that folder. */
juce::File moveToFree (const juce::File& from, const juce::File& folder, const juce::String& name, const juce::String& ext);
/** What an error of Windows about a file means, in words. */
juce::String fileProblem (juce::uint32 error);
juce::uint32 lastFileError();
} // namespace yosegi
