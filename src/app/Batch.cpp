#include "Batch.h"
#include <set>

namespace yosegi
{
using juce::File;

int Batch::count (State s) const { return (int) std::count_if (items.begin(), items.end(), [s] (auto& i) { return i->state == s; }); }
std::vector<Batch::Ptr> Batch::all (State s) const { std::vector<Ptr> r; for (auto& i : items) if (i->state == s) r.push_back (i); return r; }

void Batch::add (const juce::StringArray& paths, std::function<void (int, int)> then)
{
    struct One { File file; String below; juce::uint64 id; }; struct Found { std::vector<One> files; int others = 0; };
    jobs.start ("Look for audio files", [paths] (const Job& job)
    {
        Found r; for (auto& p : paths)
        {
            const File f (p); if (! f.isDirectory()) { if (isMediaFile (f)) r.files.push_back ({ f, {}, f.getFileIdentifier() }); else ++r.others; continue; } std::vector<File> in; for (auto& e : juce::RangedDirectoryIterator (f, true, "*", File::findFiles, File::FollowSymlinks::noCycles)) { job.check(); if (isMediaFile (e.getFile())) in.push_back (e.getFile()); }
            std::sort (in.begin(), in.end(), [] (auto& a, auto& b) { return a.getFullPathName().compareNatural (b.getFullPathName()) < 0; }); const auto top = f.getParentDirectory(); for (auto& x : in) { const auto below = x.getParentDirectory() == top ? String() : x.getParentDirectory().getRelativePathFrom (top); job.check(); r.files.push_back ({ x, below == "." ? String() : below, x.getFileIdentifier() }); }
        } return r;
    }, [this, then] (const Found& r)
    {
        std::set<String> known; for (auto& i : items) if (i->state == State::added || i->state == State::waiting || i->state == State::running) known.insert (i->from.getFullPathName().toLowerCase()); int n = 0;
        for (auto& [f, below, id] : r.files) if (known.insert (f.getFullPathName().toLowerCase()).second) { auto i = std::make_shared<Item>(); i->from = f; i->below = below; i->id = id; items.push_back (i); ++n; }
        // What a running file was to replace is an original from now on, whatever was agreed to before.
        for (auto& i : items) if (i->state == State::running && i->spare && original (i->to)) *i->spare = true; ++version; if (then) then (n, r.others);
    });
}

bool Batch::original (const File& f) const { const auto id = f.existsAsFile() ? f.getFileIdentifier() : 0; return std::any_of (items.begin(), items.end(), [&] (auto& i) { return i->from == f || (id != 0 && i->id == id); }); }
bool Batch::taken (const File& f, const std::vector<Ptr>& except) const { return std::any_of (items.begin(), items.end(), [&] (auto& i) { return i->from == f || ((i->state == State::waiting || i->state == State::running) && i->to == f && std::find (except.begin(), except.end(), i) == except.end()); }); }
std::vector<File> Batch::targets (const std::vector<Ptr>& which) const
{
    // Looked up by name, since a folder can hold thousands of files.
    std::set<String> used; auto key = [] (const File& f) { return f.getFullPathName().toLowerCase(); }; for (auto& i : items) { used.insert (key (i->from)); if (i->state == State::waiting || i->state == State::running) used.insert (key (i->to)); }
    std::vector<File> r; const String ext = String (".") + format (settings.sound.format).ext; for (auto& i : which) { const auto dir = i->below.isEmpty() ? folder : folder.getChildFile (i->below); const auto name = i->from.getFileNameWithoutExtension(); auto f = dir.getChildFile (name + ext); for (int k = 2; ! used.insert (key (f)).second; ++k) f = dir.getChildFile (name + " (" + String (k) + ")" + ext); r.push_back (f); } return r;
}

void Batch::start (const std::vector<Ptr>& which, const std::vector<Target>& to, const ConvertSettings& with)
{
    if (! busy()) done = failed = 0; for (size_t k = 0; k < which.size() && k < to.size(); ++k)
    {
        auto& i = *which[k]; if (i.state == State::waiting || i.state == State::running || std::find (items.begin(), items.end(), which[k]) == items.end()) continue; i.result.reset(); i.error.clear(); i.paused = false; if (to[k].file == File()) { i.state = State::skipped; continue; }
        i.to = to[k].file; i.replace = to[k].replace; i.with = with; i.state = State::waiting;
    } pump();
}
void Batch::pump()
{
    // Files that have been started come before new ones. One that is paused gives up its place at once, but gets one back only when there is room.
    int open = 0, going = 0; for (auto& i : items) if (i->state == State::running) { ++open; if (i->job && i->paused) i->job->paused = true; going += ! i->job || ! i->job->paused; } for (auto& i : items) if (held (*i) && ! i->job->cancelled && going < wide) { i->job->paused = false; ++going; } for (auto& i : std::vector<Ptr> (items)) if (i->state == State::waiting && ! i->paused && going < wide && open < most) { launch (i); ++open; ++going; }
    ++version; if (const bool now = busy(); now != wasBusy) { wasBusy = now; if (! now && onFinished) onFinished(); }
}
void Batch::launch (const Ptr& i)
{
    // The target may have joined the list since it was agreed on. Then it stays, and the new file gets a number.
    if (const auto was = i->to; original (was)) { for (int k = 2; i->to == was || i->to.exists() || taken (i->to, { i }); ++k) i->to = was.getSiblingFile (was.getFileNameWithoutExtension() + " (" + String (k) + ")" + was.getFileExtension()); i->replace = false; }
    i->state = State::running; i->spare = std::make_shared<std::atomic<bool>> (false); i->job = jobs.start ("Convert " + i->from.getFileName(), [from = i->from, with = i->with, to = i->to, replace = i->replace, spare = i->spare] (const Job& job) { return convert (from, with, to, replace, job, spare.get()); },
        [this, i] (Converted r) { i->job = nullptr; i->paused = false; i->state = State::done; i->result = std::move (r); ++done; pump(); }, Jobs::files, [this, i] (const String& e) { i->job = nullptr; i->paused = false; i->state = e.isEmpty() ? State::stopped : State::failed; i->error = e; failed += e.isNotEmpty(); pump(); });
}
void Batch::pause (Item& i, bool on) { if (i.state != State::waiting && i.state != State::running) return; i.paused = on; pump(); }
void Batch::cancel (Item& i) { if (i.job) i.job->cancelled = true; else if (i.state == State::waiting) i.state = State::stopped; pump(); }
void Batch::remove (const Ptr& i) { if (i->job) return; std::erase (items, i); pump(); }
void Batch::removeFinished() { std::erase_if (items, [] (auto& i) { return i->state == State::done || i->state == State::skipped; }); ++version; }
} // namespace yosegi
