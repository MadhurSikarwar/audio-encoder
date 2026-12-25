#pragma once
#include "Engine.h"

namespace yosegi
{
/** Transport on top of the engine: play, stop, seek and loop without clicks. render runs on the audio thread. setEnd and setLoop belong to one other thread, and the rest may be called anywhere. */
class Player
{
public:
    explicit Player (Engine& e) : engine (e) {}
    void play() { wantPlay = true; }
    void stop() { wantPlay = false; }
    void seek (int64 frame) { target = std::max<int64> (0, frame); position = target.load(); }
    /** Stops when this frame has been heard and goes back to `home`. Without arguments it plays on. */
    void setEnd (int64 end = -1, int64 home = 0) { asked.until = end; asked.back = home; bounds.set (asked); }
    void setLoop (bool on, int64 start, int64 end) { asked.loop = on && end - start >= 256; asked.loopStart = start; asked.loopEnd = end; bounds.set (asked); }
    /** Set while any track passes its input through, so effects run when stopped. */
    std::atomic<bool> monitoring { false };
    std::atomic<float> level { 1.f };

    bool playing() const { return wantPlay; }
    /** Timeline frame being heard now. */
    int64 heard() const { return position; }
    /** Frame the engine is rendering, ahead of `heard` by its latency. */
    int64 rendering() const { return pos.load(); }
    /** Timeline frame at the very start of the next block of output, which can lie before the start position while effects fill up. */
    int64 outputFrame() const { const auto t = target.load(); return (t >= 0 ? t : pos.load()) - engine.latency(); }
    void render (float* L, float* R, int n, Engine::Input = {});
    Engine& engine;

private:
    /** Where playback turns and where it ends. The audio thread reads them once for each block. If it took the end of a loop from one change and its start from another, it could be asked to play a negative length. */
    struct Bounds { int64 loopStart = 0, loopEnd = 0, until = -1, back = 0; int loop = 0, unused = 0; };
    Bounds asked, now; /* what was set last, and what is played: one for each thread */ Published<Bounds> bounds;
    std::atomic<bool> wantPlay { false }; std::atomic<int64> target { -1 }, position { 0 }, pos { 0 }; float fade = 0; bool rolling = false;
};
} // namespace yosegi
