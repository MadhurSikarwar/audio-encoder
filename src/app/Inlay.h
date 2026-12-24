#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

/** The app's own ornament: yosegi, Japanese wood inlay. Every track is one wood with its own weave, and shapes are cut at sixty degrees like the pieces. */
namespace yosegi::ui
{
/** Eight weaves, in the order of the track colours. */
enum class Weave { measures, blocks, feathers, pinwheel, basket, scales, checker, hemp }; // red comes last, so on a normal project it only marks what to press
constexpr int weaves = 8;

/** Four woods that go together, and the dark joint between pieces. */
struct Woods
{
    juce::Colour light, mid, dark, accent, joint;
    /** Sinks the woods into the lacquer; 0 leaves them, 1 hides them. */
    Woods dimmed (float amount) const;
    /** Brings the woods close together in tone, for places where a shape has to be read through the pattern. */
    Woods calm() const;
};
juce::uint32 woodColour (int index);
Woods woodsFor (juce::Colour base);
Weave weaveFor (juce::Colour base);

/** A fill of repeating inlay. `size` is about one motif in pixels; the pattern hangs from `origin`, turned by `angle`. */
juce::FillType inlay (juce::Graphics&, Weave, const Woods&, float size, juce::Point<float> origin = {}, float angle = 0, float opacity = 1);
void fillInlay (juce::Graphics&, const juce::Path&, juce::Colour base, float size, juce::Point<float> origin = {}, float dim = 0, float opacity = 1, bool calm = false);

/** A rectangle with its top-left and bottom-right corners cut off, like a mitred piece. */
juce::Path mitre (juce::Rectangle<float>, float cut);
/** A piece with slanted ends. Either end can stay straight. */
juce::Path slant (juce::Rectangle<float>, float lean, bool left = true, bool right = true);
juce::Path hexagon (juce::Point<float> centre, float radius, float turn = 0);

/** Clock figures built from mitred segments, with the unlit ones showing as empty slots. Returns the width used. */
float drawFigures (juce::Graphics&, const juce::String&, juce::Point<float> topLeft, float height, juce::Colour lit, juce::Colour slot);
/** The name in letters cut on the same grid. */
juce::Path wordmark (float height);
/** Six woods in a hexagon, the app's mark. */
void drawMark (juce::Graphics&, juce::Point<float> centre, float radius);

/** False when Windows is set to show no animations. */
bool motionAllowed();
inline float easeOut (float t) { t = juce::jlimit (0.f, 1.f, t); return 1 - (1 - t) * (1 - t) * (1 - t); }

/** The lid of a puzzle box: bands of inlay that slide apart along their joints. open runs from 0, shut, to 1. */
void drawLid (juce::Graphics&, juce::Rectangle<float>, float open);
} // namespace yosegi::ui
