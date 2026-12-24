#include "Player.h"

namespace yosegi
{
void Player::render (float* L, float* R, int n, Engine::Input in)
{
    const float step = (float) (1 / (0.004 * engine.sr)), lv = level; const bool live = monitoring;
    for (int at = 0; at < n;)
    {
        const bool leaving = target >= 0 || ! wantPlay;
        if (rolling && leaving && fade <= 0) { rolling = false; pos = position.load(); }
        if (! rolling)
        {
            if (const auto t = target.exchange (-1); t >= 0) pos = t;
            if (wantPlay) { if (! live) engine.reset(); rolling = true; fade = 0; }
        }
        const bool looping = loop && rolling && pos < loopEnd; int m = std::min (n - at, kBlock); if (looping) m = (int) std::min<int64> (m, loopEnd - pos); const int64 stopAt = until >= 0 ? until + engine.latency() : -1; if (rolling && stopAt > pos) m = (int) std::min<int64> (m, stopAt - pos);
        const float* shifted[64]; Engine::Input part { shifted, std::min (in.count, 64), in.midi, in.midiCount, in.midiBase + at }; for (int c = 0; c < part.count; ++c) shifted[c] = in.channels[c] + at;
        if (rolling || live) engine.process (pos, m, L + at, R + at, rolling, part); else { std::fill_n (L + at, m, 0.f); std::fill_n (R + at, m, 0.f); }
        const float goal = rolling ? (leaving ? 0.f : 1.f) : live ? 1.f : 0.f;
        for (int i = at; i < at + m; ++i) { fade = goal > fade ? std::min (goal, fade + step) : std::max (goal, fade - step); L[i] *= fade * lv; R[i] *= fade * lv; }
        if (rolling)
        {
            const int64 from = loopStart, to = loopEnd, next = looping && pos + m >= to ? from : pos + m; pos = next; int64 now = next - engine.latency();
            // Just after wrapping, what is heard still comes from the end of the loop.
            if (loop && now < from && position >= from && next >= from) now += to - from;
            if (target < 0) position = std::max<int64> (0, now);
            if (stopAt >= 0 && pos >= stopAt && wantPlay && target < 0) { wantPlay = false; seek (back); }
        }
        at += m;
    }
}
} // namespace yosegi
