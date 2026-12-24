#pragma once
#include "Session.h"
#include "Spectrum.h"

namespace yosegi
{
/** Draggable response curve over the live spectrum, with a table for exact values. */
class EqGraph : public juce::Component, public juce::SettableTooltipClient
{
public:
    EqGraph (Session&, const String& trackId, const String& fxId); void refresh(); int idealHeight() const; void paint (juce::Graphics&) override; void resized() override;
    void mouseDown (const juce::MouseEvent&) override; void mouseDrag (const juce::MouseEvent&) override; void mouseDoubleClick (const juce::MouseEvent&) override; void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override; std::function<void()> onHeight;

private:
    struct Row : juce::Component { Row (EqGraph&, int bandId); void show (const Band&, int index); void resized() override; void paint (juce::Graphics&) override; void mouseDown (const juce::MouseEvent&) override { owner.pick (id); } EqGraph& owner; int id, index = 0; bool on = true; ui::Button power { "" }, close { ui::Icon::close, "Remove band" }; ui::Choice type { "Type" }, slope { "Slope" }; ui::NumberBox freq, gain, q; BandType kind {}; };
    static constexpr int graphHeight = 180; static constexpr double lo = 20, hi = 20000, range = 24; Session& s; const String track, fx; int selected = 0; juce::OwnedArray<Row> rows; ui::Button add { "Add band", ui::Button::Style::quiet };
    /** Settings of the chosen band that few bands need. */
    ui::Segments where { { "Both", "Mid", "Side", "Left", "Right" }, "Band works on" }; ui::ParamRow move { "Dynamic range", -24, 24, 0, 0.5, "dB" }, threshold { "Above", -90, 0, -30, 0.5, "dB" }; static constexpr int detailHeight = 82; const Band* chosen() const; void showDetail(); float bandMove (int index) const; LiveSpectrum spectrum; juce::VBlankAttachment frames; int count = 0, dragId = 0; double dragX = 0, dragY = 0; juce::Point<float> last;
    const Effect* effect() const; juce::Rectangle<float> area() const { return { 0, 0, (float) getWidth(), (float) graphHeight }; } juce::Point<float> point (const Band&) const; double freqAt (float x) const; double gainAt (float y) const; int bandAt (juce::Point<float>) const; void pick (int); void change (int bandId, const std::function<void (Band&)>&, const String& key = {}); void create (BandType, double freq, double gain); void remove (int); String lane (int bandId, const char* what) const;
};
juce::Colour bandColour (int index);
} // namespace yosegi
