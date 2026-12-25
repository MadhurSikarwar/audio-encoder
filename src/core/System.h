#pragma once
#include "Juce.h"

namespace yosegi
{
/** A program running without a window. Its output can be read as it arrives, and unlike juce::ChildProcess it can be held for a while. */
class Process
{
public:
    explicit Process (const juce::StringArray& args);
    /** Ends the program if it still runs. */
    ~Process();
    bool started() const { return process != nullptr; }
    /** Waits up to `ms` for output. Returns the bytes read, 0 when there were none in time, and -1 once the program has ended and everything is read. */
    int read (char* to, int size, int ms);
    void hold (bool);
    /** Ends the program and waits until it has let go of its files. */
    void kill();
    /** Waits for the end. A program that does not come to one counts as failed. */
    juce::uint32 exitCode (int ms);

private:
    void* process = nullptr; void* pipe = nullptr; bool held = false;
    JUCE_DECLARE_NON_COPYABLE (Process)
};

/** Gives a file its final name, and fails when something with that name is already there. */
bool moveToNew (const juce::File& from, const juce::File& to);
} // namespace yosegi
