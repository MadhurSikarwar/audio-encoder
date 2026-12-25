#pragma once
#include "Jobs.h"
#include "core/Convert.h"

namespace yosegi
{
/** Files that are converted a few at a time, each on its own. The queue belongs to the session, so it goes on while its dialog is closed. */
class Batch
{
public:
    explicit Batch (Jobs& j) : jobs (j) {}
    enum class State { added, waiting, running, done, failed, stopped, skipped };
    struct Item { juce::File from; juce::uint64 id = 0; /* what Windows knows the file by, whatever path leads to it */ String below; /* the folder it goes to inside the chosen one */ State state = State::added; bool paused = false /* by the user */, replace = false; juce::File to; String error; std::optional<Converted> result; ConvertSettings with; /* as they were when it was started */ Jobs::Ptr job; std::shared_ptr<std::atomic<bool>> spare; /* set when the target joins the list while this runs */ };
    using Ptr = std::shared_ptr<Item>;
    std::vector<Ptr> items; ConvertSettings settings; juce::File folder; int version = 0; /* goes up with every change */ bool watched = false; /* the dialog is open */ int done = 0, failed = 0; /* since it last stood still */ std::function<void()> onFinished;

    /** Looks for audio in files and folders. A folder keeps its structure in the place the files go to. Files of other kinds are counted, unless they came with a folder. */
    void add (const juce::StringArray& paths, std::function<void (int found, int others)> then = {});
    /** Where these files would go with the settings as they are. Two that would get the same name are numbered, and so is one that would land on a file in the list. */
    std::vector<juce::File> targets (const std::vector<Ptr>&) const;
    /** True for the name of a source, or of a file that something else in the queue is about to write. */
    bool taken (const juce::File&, const std::vector<Ptr>& except) const;
    /** Puts files in the queue, to be made with these settings. One with an empty target is left out. */
    void start (const std::vector<Ptr>&, const std::vector<Target>& to, const ConvertSettings&);
    void pause (Item&, bool); void cancel (Item&); void remove (const Ptr&); void removeFinished();
    int count (State) const; /** True for a file that was paused, may go on, and waits for a place. */ static bool held (const Item& i) { return i.state == State::running && ! i.paused && i.job && i.job->paused; } bool busy() const { return count (State::waiting) + count (State::running) > 0; } std::vector<Ptr> all (State) const;

private:
    static constexpr int wide = 3, most = 6; // files at a time, and those together with paused ones that keep their place
    Jobs& jobs; bool wasBusy = false; bool original (const juce::File&) const; void pump(); void launch (const Ptr&);
};
} // namespace yosegi
