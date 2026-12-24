#pragma once
#include "Engine.h"

namespace yosegi
{
/** Transport on top of the engine: play, stop, seek and loop without clicks. render runs on the audio thread, the rest anywhere. */
class Player
{
public:
    explicit Player (Engine& e) : engine (e) {}
    void play() { wantPlay = true; }
    void stop() { wantPlay = false; }
    void seek (int64 frame) { target = std::max<int64> (0, frame); position = target.load(); }
    /** Stops when this frame has been heard and goes back to `home`. Without arguments it plays on. */
    void setEnd (int64 end = -1, int64 home = 0) { back = home; until = end; }
    void setLoop (bool on, int64 start, int64 end) { loopStart = start; loopEnd = end; loop = on && end - start >= 256; }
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
    std::atomic<bool> wantPlay { false }, loop { false }; std::atomic<int64> until { -1 }, back { 0 }, target { -1 }, position { 0 }, loopStart { 0 }, loopEnd { 0 }, pos { 0 }; float fade = 0; bool rolling = false;
};
} // namespace yosegi
