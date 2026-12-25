#pragma once
#include "core/Media.h"
#include <juce_events/juce_events.h>

namespace yosegi
{
/** Runs long work off the message thread, with progress and cancellation, and reports back on the message thread. */
class Jobs
{
public:
    struct State
    {
        int id = 0; String label; std::atomic<double> progress { 0 }; std::atomic<bool> cancelled { false }, paused { false };
        String message() const { const juce::ScopedLock l (lock); return text; } void setMessage (const String& s) { const juce::ScopedLock l (lock); text = s; }
    private: mutable juce::CriticalSection lock; String text;
    };
    using Ptr = std::shared_ptr<State>;
    enum Lane { light, heavy, large, files }; // heavy jobs, such as separation, run one at a time, and so do large ones, which hold whole recordings in memory. Files to convert have a lane of their own, so that paused ones stand in nobody's way

    ~Jobs() { stopAll(); }
    std::vector<Ptr> active; std::function<void()> onChange; std::function<void (const String&)> onError;

    /** done runs only on success; otherwise ended runs with an empty string for a cancelled job. */
    template <typename Work, typename Done> Ptr start (const String& label, Work work, Done done, Lane lane = light, std::function<void (const String&)> ended = {})
    {
        auto s = std::make_shared<State>(); s->id = ++last; s->label = label; active.push_back (s); if (onChange) onChange();
        (lane == heavy ? heavyPool : lane == large ? largePool : lane == files ? filePool : lightPool).addJob ([this, s, work, done, ended, life = std::weak_ptr<int> (alive)]() mutable
        {
            using R = std::invoke_result_t<Work, const Job&>; auto result = std::make_shared<std::optional<R>>(); String error; bool stopped = false;
            const Job job { [s] (double p, const String& m) { s->progress = p; if (m.isNotEmpty()) s->setMessage (m); }, [s] { return s->cancelled.load(); }, [s] { return s->paused.load(); } };
            try { job.check(); *result = work (job); } catch (const Cancelled&) { stopped = true; } catch (const std::exception& e) { error = String::fromUTF8 (e.what()); if (error.isEmpty()) error = "Something went wrong"; }
            juce::MessageManager::callAsync ([this, s, result, error, stopped, done, ended, life]() mutable
            {
                if (life.expired()) return; std::erase (active, s); if (onChange) onChange();
                if (*result) done (std::move (**result)); else { if (! stopped && ! ended && onError) onError (error); if (ended) ended (stopped ? String() : error); }
            });
        });
        return s;
    }
    void cancel (int id) { for (auto& s : active) if (s->id == id) s->cancelled = true; }
    void stopAll() { alive.reset(); for (auto& s : active) s->cancelled = true; lightPool.removeAllJobs (true, 8000); heavyPool.removeAllJobs (true, 8000); largePool.removeAllJobs (true, 8000); filePool.removeAllJobs (true, 8000); }

private:
    int last = 0; std::shared_ptr<int> alive = std::make_shared<int> (0);
    juce::ThreadPool lightPool { juce::ThreadPoolOptions{}.withNumberOfThreads (4) }, heavyPool { juce::ThreadPoolOptions{}.withNumberOfThreads (1) }, largePool { juce::ThreadPoolOptions{}.withNumberOfThreads (1) }, filePool { juce::ThreadPoolOptions{}.withNumberOfThreads (6) };
};
} // namespace yosegi
