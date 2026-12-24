#pragma once
#include "Model.h"

namespace yosegi
{
/** The response of a room, cut into pieces and transformed, ready to be laid over any sound. */
struct Impulse
{
    static constexpr int block = 512, bins = block + 1;
    int pieces = 0; std::vector<float> re[2], im[2]; // [channel][piece * bins + bin]
};
/** Left and right response of one of the built-in rooms at a rate, computed from its size and materials. */
struct Response { std::vector<float> l, r; double seconds = 1; /* time to fall by 60 dB */ };
std::shared_ptr<const Response> roomResponse (int room, double sr);
/** The response an effect asks for, with its decay applied. Slow the first time, so never call it from the audio thread. */
std::shared_ptr<const Impulse> impulseFor (const Effect&, double sr);
} // namespace yosegi
