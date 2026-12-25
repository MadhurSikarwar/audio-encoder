#pragma once
#include "EqGraph.h"

namespace yosegi
{
/** Right-hand panel: effects of the selected strip, track properties and clip properties. */
class Inspector : public juce::Component, private Session::Listener
{
public:
    explicit Inspector (Session&); ~Inspector() override; void paint (juce::Graphics&) override; void resized() override; void showTab (int);

private:
    struct Page : juce::Component { virtual void refresh() = 0; virtual int idealHeight() const = 0; };
    class FxCard; class FxPage; class TrackPage; class ClipPage; struct Tabs;
    Session& s; juce::OwnedArray<ui::Button> tabs; juce::Viewport view; std::unique_ptr<Page> page; int tab = 0; String shown; juce::VBlankAttachment frames; ui::Segments scope { { "Track", "Clip" }, "Effects of" }; ui::Button bypass { "Bypass all", ui::Button::Style::quiet }, presets { "Presets" }, add { "Add effect" };
    void sessionChanged (int) override; void rebuild(); void markTabs (int open); void layoutPage(); void presetMenu(); void addMenu();
};
} // namespace yosegi
