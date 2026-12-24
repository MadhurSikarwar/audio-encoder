#pragma once
#include "Session.h"

namespace yosegi
{
/** Imported files with their stems underneath. */
class MediaPanel : public juce::Component, public juce::FileDragAndDropTarget, private juce::ListBoxModel, private Session::Listener
{
public:
    explicit MediaPanel (Session&); ~MediaPanel() override { s.remove (this); list.setModel (nullptr); } void paint (juce::Graphics&) override; void resized() override;
    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; } void fileDragEnter (const juce::StringArray&, int, int) override { over = true; repaint(); } void fileDragExit (const juce::StringArray&) override { over = false; repaint(); } void filesDropped (const juce::StringArray& f, int, int) override { over = false; repaint(); s.importFiles (f); }

private:
    Session& s; ui::Button import { "Import" }; juce::ListBox list { "Media" }; std::vector<String> rows; bool over = false;
    int getNumRows() override { return (int) rows.size(); } void paintListBoxItem (int, juce::Graphics&, int, int, bool) override; void listBoxItemClicked (int, const juce::MouseEvent&) override; void listBoxItemDoubleClicked (int, const juce::MouseEvent&) override; void returnKeyPressed (int) override; var getDragSourceDescription (const juce::SparseSet<int>&) override; String getNameForRow (int) override; void sessionChanged (int) override; const Media* at (int) const;
};
} // namespace yosegi
