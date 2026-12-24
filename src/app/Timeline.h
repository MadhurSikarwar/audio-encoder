#pragma once
#include "Look.h"
#include "Session.h"

namespace yosegi
{
/** Adds an entry to a menu. */
void item (juce::PopupMenu&, const String& label, std::function<void()> action, bool enabled = true, const String& key = {}, bool ticked = false, bool danger = false);
void showMenu (juce::PopupMenu, juce::Component* at = nullptr);

constexpr int headWidth = 218;

/** Clips, automation, markers and the ruler. Painted into a buffer that is redrawn only when something changes. */
class TimelineCanvas : public juce::Component, public juce::FileDragAndDropTarget, public juce::DragAndDropTarget
{
public:
    explicit TimelineCanvas (Session&);
    static constexpr int ruler = 26, marks = 18, top = ruler + marks;
    int scroll = 0; std::function<void()> onScroll; int contentHeight() const;
    void paint (juce::Graphics&) override; void resized() override;
    void mouseDown (const juce::MouseEvent&) override; void mouseDrag (const juce::MouseEvent&) override; void mouseUp (const juce::MouseEvent&) override; void mouseMove (const juce::MouseEvent&) override; void mouseExit (const juce::MouseEvent&) override; void mouseDoubleClick (const juce::MouseEvent&) override; void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override; void mouseMagnify (const juce::MouseEvent&, float) override;
    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; } void fileDragEnter (const juce::StringArray&, int, int) override { dropping = true; repaint(); } void fileDragExit (const juce::StringArray&) override { dropping = false; repaint(); } void filesDropped (const juce::StringArray&, int, int) override;
    bool isInterestedInDragSource (const SourceDetails& d) override { return d.description.toString().startsWith ("media:"); } void itemDragEnter (const SourceDetails&) override { dropping = true; repaint(); } void itemDragExit (const SourceDetails&) override { dropping = false; repaint(); } void itemDropped (const SourceDetails&) override;
    bool dragging() const { return drag != nullptr; }
    double x (double frame) const { return (frame - s.view.start) / s.view.fpp; }
    double frameAt (double px) const { return std::max (0.0, s.view.start + px * s.view.fpp); }

private:
    enum class Part { ruler, marks, marker, nothing, lane, clip, left, right, fadeIn, fadeOut, point };
    struct Hit { Part part = Part::nothing; String track, clip, marker; int point = -1, y = 0; };
    Session& s; bool dropping = false; int hoverX = -1; std::unique_ptr<juce::TextEditor> rename;
    using Drag = std::function<void (const juce::MouseEvent&, const String& key)>; Drag drag; std::function<void (bool moved)> release; bool moved = false; int dragId = 0;
    Hit hit (juce::Point<int>) const; std::vector<int64> targets (const std::set<String>& skip) const; int64 snapped (double frame, const std::vector<int64>&) const;
    void paintClip (juce::Graphics&, const Track&, const Clip&, int y, int h); void paintAutomation (juce::Graphics&, const Track&, int lane, int y);
    void rangeDrag (const juce::MouseEvent&, std::function<void()> click); void clipDrag (const Hit&, const juce::MouseEvent&); void edgeDrag (const Hit&); void pointDrag (const Hit&, const juce::MouseEvent&); void menuFor (const Hit&, double frame); void renameMarker (const String&);
};

/** Name and switches of one track, at the left of its clips. */
class TrackHead : public juce::Component
{
public:
    TrackHead (Session&, const String& trackId); void refresh(); void paint (juce::Graphics&) override; void resized() override; void mouseDown (const juce::MouseEvent&) override; void mouseDrag (const juce::MouseEvent&) override; void mouseMove (const juce::MouseEvent&) override; void mouseDoubleClick (const juce::MouseEvent&) override { name.showEditor(); }
    const String id; void showLevel();

private:
    Session& s; juce::Label name; ui::Button mute { "M", ui::Button::Style::tag }, solo { "S", ui::Button::Style::tag }, arm { "R", ui::Button::Style::tag }, lane { "Auto", ui::Button::Style::tag }, more { ui::Icon::more, "Track menu" }; int startHeight = 0; bool sizing = false; float level = -90; void menu();
};

class Timeline : public juce::Component, private Session::Listener, private juce::ScrollBar::Listener
{
public:
    explicit Timeline (Session&); ~Timeline() override; void resized() override; void paint (juce::Graphics&) override; TimelineCanvas canvas;

private:
    struct Playhead : juce::Component { explicit Playhead (Timeline& t) : owner (t) { setInterceptsMouseClicks (false, false); } void paint (juce::Graphics&) override; Timeline& owner; float x = -10; };
    struct Heads : juce::Component { void paint (juce::Graphics& g) override { g.fillAll (ui::col::base); } };
    struct Empty : juce::Component { explicit Empty (Session&); void paint (juce::Graphics&) override; void resized() override; ui::Button import { "Import files", ui::Button::Style::primary }, open { "Open project" }, track { "Add empty track" }; };
    Session& s; Playhead playhead { *this }; Heads heads; Empty empty; juce::OwnedArray<TrackHead> rows; juce::ScrollBar across { false }; ui::Button addTrack { ui::Icon::plus, "Add track or bus" }; juce::VBlankAttachment frames; int meterTick = 0;
    void sessionChanged (int) override; void scrollBarMoved (juce::ScrollBar*, double) override; void layoutHeads(); void tick();
};
} // namespace yosegi
