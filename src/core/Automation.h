#pragma once
#include "Model.h"

/** Curves that move a control over time. A lane names what it moves:
    "volume", "pan", "mute", "send:<bus>", "fx:<effect>:on", "fx:<effect>:<parameter key>", "fx:<effect>:band<n>.freq|gain|q" for EQ bands and "fx:<effect>:p<n>" for plugins. */
namespace yosegi
{
struct LaneInfo
{
    String label, unit; double lo = 0, hi = 1, value = 0; // value is what applies without points
    double step = 0.1; bool log = false, stepped = false; std::vector<const char*> options;
    /** 0 to 1 along the control's own scale, and back. */
    double position (double v) const { return log ? std::log (std::max (lo, v) / lo) / std::log (hi / lo) : (v - lo) / (hi - lo); }
    double at (double position) const;
    String text (double v) const;
};
/** What a lane moves. Empty when it no longer exists. */
std::optional<LaneInfo> laneInfo (const Project&, const Track&, const String& lane);
/** Every lane a track can have, apart from those of plugins. */
std::vector<String> possibleLanes (const Project&, const Track&);

const std::vector<AutoPoint>& lanePoints (const Track&, const String& lane);
/** Makes the lane when it is new. */
std::vector<AutoPoint>& lanePoints (Track&, const String& lane);
inline bool automated (const Track& t, const String& lane) { return ! lanePoints (t, lane).empty(); }

/** Value of a curve. Stepped curves hold each point until the next; logarithmic ones move evenly in octaves or decades. */
double curveAt (const std::vector<AutoPoint>&, int64 frame, bool stepped = false, bool log = false);

/** Factor of a clip's volume line at a frame counted from the start of the clip. Its lowest point is silence. */
double lineGain (const Clip&, int64 frame);

/** Forgets lanes whose effect, band or bus is gone. */
void tidyLanes (const Project&, Track&);
/** Effect id and what is moved in it, for lanes that belong to an effect. */
std::pair<String, String> effectLane (const String& lane);
} // namespace yosegi
