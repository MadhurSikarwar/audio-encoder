#pragma once
#include "Session.h"
#include "Spectrum.h"

namespace yosegi
{
/** Peak and average level as inlay that lights up piece by piece, with a held peak and a clip light that stays on until clicked. */
class LevelMeter : public juce::Component, public juce::SettableTooltipClient
{
public:
    LevelMeter() { setTooltip ("Click to clear the clip light"); } void feed (Meter*, bool alive); /** Shows a level that is not in the mix, such as an input. */ void feed (float left, float right); void paint (juce::Graphics&) override; void mouseDown (const juce::MouseEvent&) override { clip = false; repaint(); } juce::Colour wood = ui::col::skin;

private:
    std::array<float, 2> peak { -90, -90 }, rms { -90, -90 }, hold { -90, -90 }; std::array<int, 2> age {}; bool clip = false;
};

/** The letter of a track group, in a small hexagon. */
void drawGroup (juce::Graphics&, int group, juce::Point<float> centre);

class Strip : public juce::Component
{
public:
    Strip (Session&, const String& id); void refresh(); void tick(); void paint (juce::Graphics&) override; void resized() override; void mouseDown (const juce::MouseEvent&) override { s.selectTrack (id); } const String id;

private:
    struct SendRow : juce::Component { SendRow (Session&, String track, String bus); void paint (juce::Graphics&) override; void resized() override; void mouseUp (const juce::MouseEvent&) override; Session& s; String track, bus, name; ui::Control knob { ui::Control::Kind::knob }; bool on = false, pre = false; };
    Session& s; ui::Control pan { ui::Control::Kind::knob }, fader { ui::Control::Kind::fader }; ui::Button mute { "M", ui::Button::Style::tag }, solo { "S", ui::Button::Style::tag }, out { "Master" }; ui::NumberBox db; LevelMeter meter; juce::OwnedArray<SendRow> sends; bool selected = false; int group = 0; String name; juce::Colour colour; Track::Kind kind; String panText;
};

/** Master loudness figures and spectrum. */
class MasterView : public juce::Component
{
public:
    explicit MasterView (Session&); void tick(); void paint (juce::Graphics&) override; void resized() override;

private:
    Session& s; LiveSpectrum spectrum; ui::Button reset { "Reset" }, mono { "Mono", ui::Button::Style::tag }, image { "Image", ui::Button::Style::tag }; juce::Rectangle<int> graph, scale, figures, phase; float shownPhase = 0, imageScale = 0.05f; void paintPhase (juce::Graphics&); void paintImage (juce::Graphics&); void paintFigures (juce::Graphics&); int count = 0; std::array<String, 5> values; struct Tri { juce::Path shape; int col, row; bool up; }; std::vector<Tri> tris; juce::Path field; int cols = 0, rows = 0;
};

class Mixer : public juce::Component, private Session::Listener
{
public:
    explicit Mixer (Session&); ~Mixer() override { s.remove (this); } void resized() override; void paint (juce::Graphics& g) override { g.fillAll (ui::col::base); }

private:
    Session& s; juce::Viewport view; juce::Component row; juce::OwnedArray<Strip> strips; Strip master; MasterView info; juce::VBlankAttachment frames; int count = 0; void sessionChanged (int) override; void layout();
};

/** Six petals around the play sign. While playing they count the beats, or the seconds when no tempo is set. */
class PlayButton : public ui::Button
{
public:
    PlayButton() : ui::Button (ui::Icon::play, "Play or pause (Space)") {} void paintButton (juce::Graphics&, bool over, bool down) override; void setPetal (int p, int of) { if (p != petal || of != petals) { petal = p; petals = of; repaint(); } }

private:
    int petal = -1, petals = 6;
};

class Transport : public juce::Component, private Session::Listener
{
public:
    explicit Transport (Session&); ~Transport() override { s.remove (this); } void paint (juce::Graphics&) override; void resized() override;

private:
    Session& s; PlayButton playButton; ui::Button start { ui::Icon::start, "Go to start (Home)", ui::Button::Style::normal }, record { ui::Icon::record, "Record on armed tracks (R)", ui::Button::Style::normal }, loop { ui::Icon::loop, "Loop the time selection (L)", ui::Button::Style::normal }, click { ui::Icon::click, "Metronome (K)", ui::Button::Style::normal }, options { ui::Icon::more, "Recording options" }, tap { "Tap", ui::Button::Style::quiet }, beatOne { "Set beat 1", ui::Button::Style::quiet };
    ui::Segments compare { { "Original", "Processed", "Reference" }, "Compare" }; ui::NumberBox bpm, bar; juce::Rectangle<int> clock, barText, tempoText, info; String time, position; juce::VBlankAttachment frames; void sessionChanged (int) override; void tick(); void showTempo(); double bpmValue = 0, barValue = 4;
};
} // namespace yosegi
