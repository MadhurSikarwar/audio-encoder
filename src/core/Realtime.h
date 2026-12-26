#pragma once
#include "Juce.h"

/** What other threads and the sound thread hand each other. Nobody waits here, and the sound thread takes no memory and gives none back. */
namespace yosegi
{
/** A whole description, from one thread to the sound thread. The sound thread takes the newest one at the start of a block and keeps it as long as it likes. What it lets go of is freed by the thread that gives, so a file is never closed while a sound card waits. */
template <typename T> class Handover
{
public:
    Handover() : current (new T()) {} ~Handover() { delete pending.load(); delete current; for (auto& r : retired) delete r.load(); }

    /** Giving thread. One that has not been taken yet is replaced. */
    void give (std::unique_ptr<T> next) { collect(); delete pending.exchange (next.release(), std::memory_order_acq_rel); }
    /** Giving thread. True until the last one has been taken. */
    bool waiting() const { return pending.load (std::memory_order_acquire) != nullptr; }
    /** Giving thread. Frees what the sound thread has let go of. */
    void collect() { for (auto& r : retired) delete r.exchange (nullptr, std::memory_order_acq_rel); }
    /** Sound thread. Calls changed (old, new) when there is a new one. When there is no place for the old one, because nobody has collected for as many changes as there are places, the new one waits for the next block. */
    template <typename F> const T& take (F&& changed)
    {
        if (pending.load (std::memory_order_relaxed) != nullptr) for (auto& r : retired) if (r.load (std::memory_order_acquire) == nullptr) { if (auto* next = pending.exchange (nullptr, std::memory_order_acq_rel)) { auto* old = std::exchange (current, next); changed (*old, *next); r.store (old, std::memory_order_release); } break; } return *current;
    }

private:
    std::atomic<T*> pending { nullptr }; T* current; std::array<std::atomic<T*>, 8> retired {}; Handover (const Handover&) = delete; Handover& operator= (const Handover&) = delete;
};

/** Messages of up to three bytes from any number of threads to the sound thread. Each place has a turn, which says who may use it next. Somebody who is interrupted while writing holds up the messages after theirs, but never the reader. */
class KeyQueue
{
public:
    struct Key { double time = 0; /* seconds, of the clock that MIDI devices use */ std::array<juce::uint8, 3> data {}; juce::uint8 size = 0; };
    KeyQueue() { for (juce::uint32 i = 0; i < places; ++i) cells[i].turn.store (i, std::memory_order_relaxed); }
    /** False when it is full, which `lost` remembers. */
    bool push (const Key& k)
    {
        for (auto at = in.load (std::memory_order_relaxed);;)
        {
            auto& c = cells[at % places]; const auto ahead = (juce::int32) (c.turn.load (std::memory_order_acquire) - at); if (ahead < 0) { lost = true; return false; } if (ahead > 0) { at = in.load (std::memory_order_relaxed); continue; }
            if (in.compare_exchange_weak (at, at + 1, std::memory_order_relaxed)) { c.key = k; c.turn.store (at + 1, std::memory_order_release); return true; }
        }
    }
    /** Sound thread only. */
    bool pop (Key& k) { auto& c = cells[out % places]; if (c.turn.load (std::memory_order_acquire) != out + 1) return false; k = c.key; c.turn.store (out + places, std::memory_order_release); ++out; return true; }
    static constexpr juce::uint32 places = 1024; std::atomic<bool> lost { false };

private:
    struct Cell { std::atomic<juce::uint32> turn { 0 }; Key key; }; std::array<Cell, places> cells; std::atomic<juce::uint32> in { 0 }; juce::uint32 out = 0;
};
} // namespace yosegi
