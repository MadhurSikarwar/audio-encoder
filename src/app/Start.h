#pragma once
#include "Session.h"

namespace yosegi
{
/** Shown while the project is empty: the lid of a puzzle box that slides open when files are dragged over it. */
class Start : public juce::Component, public juce::FileDragAndDropTarget, public juce::DragAndDropTarget
{
public:
    explicit Start (Session&); void paint (juce::Graphics&) override; void resized() override; void visibilityChanged() override;
    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; } void fileDragEnter (const juce::StringArray&, int, int) override { over = true; } void fileDragExit (const juce::StringArray&) override { over = false; } void filesDropped (const juce::StringArray& f, int, int) override { over = false; s.importFiles (f, 0); }
    bool isInterestedInDragSource (const SourceDetails& d) override { return d.description.toString().startsWith ("media:"); } void itemDragEnter (const SourceDetails&) override { over = true; } void itemDragExit (const SourceDetails&) override { over = false; } void itemDropped (const SourceDetails& d) override { over = false; s.place (d.description.toString().substring (6), 0); }
    /** Jumps to a state, for pictures in the tests. */
    void pose (float amount) { open = goal = amount; posed = true; repaint(); }

private:
    Session& s; bool over = false, posed = false; float open = 0, goal = 0, from = 0; juce::uint32 since = 0; juce::Rectangle<int> plaque; ui::Button import { "Import files", ui::Button::Style::primary }, project { "Open project" }, track { "Add empty track" }; juce::VBlankAttachment frames; void tick(); void go (float to);
};
} // namespace yosegi
