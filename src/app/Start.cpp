#include "Start.h"

namespace yosegi
{
using namespace ui; using juce::Graphics; using Just = juce::Justification;

Start::Start (Session& x) : s (x), frames (this, [this] { tick(); })
{
    for (auto* b : { &import, &project, &track }) addAndMakeVisible (b); import.onClick = [this] { s.openDialog ("import", "place"); }; project.onClick = [this] { s.openDialog ("open", {}); }; track.onClick = [this] { s.addTrack(); }; setTitle ("Start");
}
void Start::go (float to) { if (goal == to) return; from = open; goal = to; since = juce::Time::getMillisecondCounter(); if (! motionAllowed()) { open = goal; repaint(); } }
void Start::visibilityChanged() { if (isVisible() && ! posed && motionAllowed()) { open = 1; goal = 1; go (0); } } // the box closes itself once, when the screen first appears
void Start::tick()
{
    if (posed) return; go (over ? 0.4f : 0.f); if (open == goal) return; const float t = easeOut ((float) (juce::Time::getMillisecondCounter() - since) / 650.f); open = t >= 1 ? goal : from + (goal - from) * t; repaint();
}
void Start::resized()
{
    plaque = getLocalBounds().withSizeKeepingCentre (std::min (getWidth() - 24, 470), std::min (getHeight() - 16, 232)); auto r = plaque.reduced (24, 22).removeFromBottom (30); const int w = import.idealWidth() + project.idealWidth() + track.idealWidth() + 34; r = r.withSizeKeepingCentre (std::min (w, r.getWidth()), 30); for (auto* b : { &import, &project, &track }) { b->setBounds (r.removeFromLeft (b->idealWidth() + 6)); r.removeFromLeft (8); }
}
void Start::paint (Graphics& g)
{
    drawLid (g, getLocalBounds().toFloat(), open); const auto p = plaque.toFloat(); g.setColour (juce::Colours::black.withAlpha (0.4f)); g.fillPath (mitre (p.expanded (7), 30)); g.setColour (col::well); g.fillPath (mitre (p, 26)); g.setColour (col::frame); g.strokePath (mitre (p.reduced (5), 23), juce::PathStrokeType (1));
    auto r = plaque.reduced (24, 24); auto w = wordmark (46); const auto b = w.getBounds(); w.applyTransform (juce::AffineTransform::translation ((float) r.getCentreX() - b.getCentreX(), (float) r.getY() + 4 - b.getY())); g.setColour (col::skin); g.fillPath (w); r.removeFromTop (66); g.setColour (col::brass); g.setFont (type (17, semibold)); g.drawText (over ? "Let go to add them" : "Drop your recordings here", r.removeFromTop (24), Just::centred); g.setColour (col::text); g.setFont (type (13.5f)); g.drawFittedText ("Songs, takes, voice or video. Each file gets its own track.", r.removeFromTop (24), Just::centred, 1, 1.f);
}
} // namespace yosegi
