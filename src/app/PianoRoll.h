#pragma once
#include "Look.h"
#include "Session.h"
#include <set>

namespace yosegi
{
/** Notes of the chosen MIDI clip, under the timeline and lined up with it. */
class PianoRoll : public juce::Component, private Session::Listener
{
public:
    explicit PianoRoll (Session&); ~PianoRoll() override { s.remove (this); } void paint (juce::Graphics&) override; void resized() override;
    /** Keys that act on chosen notes. False when there is nothing for them to do. */
    bool handleKey (const juce::KeyPress&);
    /** True when there are notes to show, or an instrument to write some for. */
    static bool wanted (const Session&);

    /** The grid of notes. */
    class Canvas : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        explicit Canvas (PianoRoll&); void paint (juce::Graphics&) override; void mouseDown (const juce::MouseEvent&) override; void mouseDrag (const juce::MouseEvent&) override; void mouseUp (const juce::MouseEvent&) override; void mouseMove (const juce::MouseEvent&) override; void mouseDoubleClick (const juce::MouseEvent&) override; void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        float x (double frame) const; double frameAt (float px) const; float y (int pitch) const; int pitchAt (float py) const; int gridHeight() const { return getHeight() - lane; } static constexpr int lane = 46; // for velocities

    private:
        enum class Part { none, body, left, right, velocity }; struct Hit { Part part = Part::none; int note = -1; }; Hit hit (juce::Point<float>) const; void create (const juce::MouseEvent&); void menu (const juce::MouseEvent&);
        PianoRoll& o; std::function<void (const juce::MouseEvent&, const String& key)> drag; juce::Rectangle<float> box; int gesture = 0, sounding = -1; bool moved = false; void sound (int pitch, int velocity); friend class PianoRoll;
    };
    Canvas canvas { *this };

private:
    struct Keys : juce::Component { explicit Keys (PianoRoll& r) : o (r) { setTitle ("Piano keys"); } void paint (juce::Graphics&) override; void mouseDown (const juce::MouseEvent& e) override { mouseDrag (e); } void mouseDrag (const juce::MouseEvent&) override; void mouseUp (const juce::MouseEvent&) override; PianoRoll& o; int down = -1; };
    struct Playhead : juce::Component { Playhead() { setInterceptsMouseClicks (false, false); } void paint (juce::Graphics&) override; float x = -10; };
    Session& s; Keys keys { *this }; Playhead playhead; ui::Choice grid { "Note grid" }; ui::Button quantiseButton { "Quantise" }, typing { "Letter keys", ui::Button::Style::normal }; ui::ParamRow strength { "Strength", 0, 100, 100, 1, "%" }, swing { "Swing", 0, 100, 0, 1, "%" }, velocity { "Loudness", 1, 127, 100, 1, "" };
    double top = 84; int rowH = 11; std::set<int> chosen; String shown; int64 lastLength = 0; juce::VBlankAttachment frames;
    const Clip* clip() const { return s.selectedNotes(); } int64 origin() const { const auto* c = clip(); return c ? c->start - c->offset : 0; } double gridBeats() const; int64 snapped (double frame, bool down = false) const; juce::Colour wood() const;
    void edit (const std::function<void (Clip&)>&, const String& key = {}); void removeChosen(); void moveChosen (int64 frames, int pitch, const String& key); void quantiseChosen(); std::vector<int> targets() const; void sessionChanged (int) override; void reveal(); void showValues(); void scrollTo (double);
};
} // namespace yosegi
