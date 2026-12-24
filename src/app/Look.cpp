#include "Look.h"
#include <BinaryData.h>

namespace yosegi::ui
{
using namespace juce;

static Typeface::Ptr face (Weight w)
{
    static const Typeface::Ptr f[] { Typeface::createSystemTypefaceFor (BinaryData::IBMPlexSansCondensedRegular_ttf, BinaryData::IBMPlexSansCondensedRegular_ttfSize), Typeface::createSystemTypefaceFor (BinaryData::IBMPlexSansCondensedMedium_ttf, BinaryData::IBMPlexSansCondensedMedium_ttfSize),
        Typeface::createSystemTypefaceFor (BinaryData::IBMPlexSansCondensedSemiBold_ttf, BinaryData::IBMPlexSansCondensedSemiBold_ttfSize) };
    return f[w];
}
Font type (float size, Weight w) { return Font (FontOptions (face (w)).withPointHeight (size)); }
int textWidth (const String& s, const Font& f) { return (int) std::ceil (GlyphArrangement::getStringWidth (f, s)); }

String timeText (int64 frames, double rate, int decimals)
{
    const double s = std::max (0.0, (double) frames / rate); const auto unit = std::pow (10.0, decimals); auto ticks = (int64) std::llround (s * unit); const auto perMin = (int64) (60 * unit); const auto m = ticks / perMin; ticks %= perMin;
    return String (m) + ":" + (decimals ? String ((double) ticks / unit, decimals).paddedLeft ('0', decimals + 3) : String (ticks).paddedLeft ('0', 2));
}

void draw (Graphics& g, Icon icon, Rectangle<float> r, Colour c)
{
    const auto b = r.withSizeKeepingCentre (14, 14); const float x = b.getX(), y = b.getY(); Path p; g.setColour (c); auto stroke = [&] (float w = 1.6f) { g.strokePath (p, PathStrokeType (w, PathStrokeType::curved, PathStrokeType::rounded)); };
    switch (icon)
    {
        case Icon::none: break;
        case Icon::play: p.addTriangle (x + 3, y + 1.5f, x + 12.5f, y + 7, x + 3, y + 12.5f); g.fillPath (p); break;
        case Icon::pause: g.fillRect (x + 2.5f, y + 2, 3.2f, 10.f); g.fillRect (x + 8.3f, y + 2, 3.2f, 10.f); break;
        case Icon::stop: g.fillRect (x + 2.5f, y + 2.5f, 9.f, 9.f); break;
        case Icon::start: g.fillRect (x + 1.5f, y + 2, 2.f, 10.f); p.addTriangle (x + 12.5f, y + 2, x + 12.5f, y + 12, x + 4.5f, y + 7); g.fillPath (p); break;
        case Icon::record: g.fillEllipse (x + 2, y + 2, 10, 10); break;
        case Icon::loop: p.startNewSubPath (x + 4, y + 11); p.lineTo (x + 3.5f, y + 11); p.addArc (x + 0.8f, y + 3, 5.5f, 8, MathConstants<float>::pi, MathConstants<float>::twoPi); p.lineTo (x + 10, y + 3); p.startNewSubPath (x + 8, y + 0.8f); p.lineTo (x + 10.4f, y + 3); p.lineTo (x + 8, y + 5.2f); p.startNewSubPath (x + 10.3f, y + 3); p.addArc (x + 7.8f, y + 3, 5.5f, 8, 0.2f, MathConstants<float>::pi); p.lineTo (x + 6, y + 11); stroke (1.5f); break;
        case Icon::undo: case Icon::redo: { p.startNewSubPath (x + 4.5f, y + 1.8f); p.lineTo (x + 1.5f, y + 4.8f); p.lineTo (x + 4.5f, y + 7.8f); p.startNewSubPath (x + 1.8f, y + 4.8f); p.lineTo (x + 8.5f, y + 4.8f); p.addArc (x + 5.2f, y + 4.8f, 7, 7, 0, MathConstants<float>::pi); p.lineTo (x + 5, y + 11.8f); if (icon == Icon::redo) p.applyTransform (AffineTransform::scale (-1, 1, b.getCentreX(), 0)); stroke(); break; }
        case Icon::close: p.startNewSubPath (x + 3, y + 3); p.lineTo (x + 11, y + 11); p.startNewSubPath (x + 11, y + 3); p.lineTo (x + 3, y + 11); stroke(); break;
        case Icon::plus: g.fillRect (x + 6.1f, y + 1.5f, 1.8f, 11.f); g.fillRect (x + 1.5f, y + 6.1f, 11.f, 1.8f); break;
        case Icon::minus: g.fillRect (x + 1.5f, y + 6.1f, 11.f, 1.8f); break;
        case Icon::split: g.fillRect (x + 6.3f, y, 1.4f, 14.f); g.fillRect (x, y + 4, 4.6f, 6.f); g.fillRect (x + 9.4f, y + 4, 4.6f, 6.f); break;
        case Icon::arrow: p.startNewSubPath (x + 3, y + 1); p.lineTo (x + 11.5f, y + 8); p.lineTo (x + 7.6f, y + 8.4f); p.lineTo (x + 9.6f, y + 12.4f); p.lineTo (x + 7.6f, y + 13.3f); p.lineTo (x + 5.7f, y + 9.3f); p.lineTo (x + 3, y + 11.8f); p.closeSubPath(); g.fillPath (p); break;
        case Icon::more: for (float d : { 1.5f, 6.f, 10.5f }) g.fillEllipse (x + d, y + 6, 2.2f, 2.2f); break;
        case Icon::click: p.startNewSubPath (x + 4.5f, y + 1.5f); p.lineTo (x + 9.5f, y + 1.5f); p.lineTo (x + 12, y + 12.5f); p.lineTo (x + 2, y + 12.5f); p.closeSubPath(); p.startNewSubPath (x + 7, y + 9.5f); p.lineTo (x + 11.5f, y + 3.5f); stroke (1.4f); break;
    }
}

/* ---------- widgets ---------- */
void Button::paintButton (Graphics& g, bool over, bool down)
{
    const auto r = getLocalBounds().toFloat(); const bool lit = getToggleState(), off = ! isEnabled(); Colour fill = col::raised, edgeCol = col::line, ink_ = col::text;
    switch (style)
    {
        case Style::primary: fill = off ? col::raised : over ? col::brass.brighter (0.15f) : col::brass; edgeCol = off ? col::line : fill; ink_ = col::ink; break;
        case Style::quiet: fill = over && ! off ? col::hover : Colours::transparentBlack; edgeCol = Colours::transparentBlack; ink_ = lit ? onColour : col::text; if (lit && icon != Icon::none) { fill = onColour; ink_ = col::ink; } break;
        default: if (lit) { fill = edgeCol = onColour; ink_ = col::ink; } else if (over && ! off) { fill = col::hover; ink_ = col::skin; }
    }
    if (down && ! off && style != Style::primary) fill = lit ? fill.darker (0.2f) : col::well;
    if (off) { ink_ = col::faint; if (lit) fill = fill.withAlpha (0.4f); }
    const float round = style == Style::segment ? 0.f : 2.f; g.setColour (fill); g.fillRoundedRectangle (r.reduced (0.5f), round);
    if (! edgeCol.isTransparent()) { g.setColour (edgeCol); g.drawRoundedRectangle (r.reduced (0.5f), round, 1.f); }
    if (hasKeyboardFocus (false)) { g.setColour (col::brass); g.drawRoundedRectangle (r.reduced (0.5f), round, 1.f); }
    if (icon != Icon::none) draw (g, icon, r, ink_);
    else { g.setColour (ink_); g.setFont (type (style == Style::tag ? 12.f : 13.f, style == Style::primary || style == Style::tag ? semibold : regular)); g.drawText (getButtonText(), getLocalBounds().reduced (style == Style::tag || style == Style::segment ? 2 : 6, 0), Justification::centred, true); }
}

NumberBox::NumberBox()
{
    setEditable (true, true, false); setJustificationType (Justification::centredRight); setFont (type()); setColour (textColourId, col::text); setColour (backgroundColourId, col::well); setColour (textWhenEditingColourId, col::skin); setColour (backgroundWhenEditingColourId, col::well); setBorderSize ({ 0, 4, 0, 5 });
}
String NumberBox::format (double v) const { auto s = num (v, digits); if (s.containsChar ('.')) s = s.trimCharactersAtEnd ("0").trimCharactersAtEnd ("."); if (s == "-0") s = "0"; return unit.isEmpty() ? s : s + " " + unit; }
TextEditor* NumberBox::createEditorComponent()
{
    auto* e = Label::createEditorComponent(); e->setJustification (Justification::centredRight); e->setText (num (value, digits), false); MessageManager::callAsync ([w = SafePointer<TextEditor> (e)] { if (w) w->selectAll(); }); return e;
}
void NumberBox::textWasEdited()
{
    const auto t = getText().trim().replaceCharacter (',', '.'); if (t.isEmpty() || ! t.containsAnyOf ("0123456789")) { setText (format (value), dontSendNotification); return; }
    double v = t.getDoubleValue(); if (t.endsWithIgnoreCase ("k") || t.endsWithIgnoreCase ("khz")) v *= 1000; value = jlimit (min, max, v); setText (format (value), dontSendNotification); if (onValue) onValue (value);
}

Control::Control (Kind k) : kind (k)
{
    setSliderStyle (k == Kind::bar ? LinearHorizontal : k == Kind::knob ? RotaryVerticalDrag : LinearVertical); setTextBoxStyle (NoTextBox, false, 0, 0); setSliderSnapsToMousePosition (k == Kind::bar); setMouseDragSensitivity (180); setVelocityModeParameters (0.6, 0, 0.06, true, ModifierKeys::shiftModifier);
    setWantsKeyboardFocus (true); setRotaryParameters (MathConstants<float>::pi * 1.25f, MathConstants<float>::pi * 2.75f, true);
}
void Control::setSpec (double min, double max, double def, double step, bool log)
{
    if (kind == Kind::fader)
    {
        // Travel follows the ear: fine around unity, coarse near silence.
        setNormalisableRange ({ min, max, [] (double, double, double p) { return p <= 0.004 ? -60.0 : p < 0.35 ? -60 + p / 0.35 * 40 : -20 + (p - 0.35) / 0.65 * 32; }, [] (double, double, double db) { return db <= -60 ? 0.0 : db < -20 ? (db + 60) / 40 * 0.35 : 0.35 + (db + 20) / 32 * 0.65; }, [step] (double lo, double hi, double v) { return jlimit (lo, hi, std::round (v / step) * step); } });
    }
    else if (log) setNormalisableRange ({ min, max, [] (double lo, double hi, double p) { return lo * std::pow (hi / lo, p); }, [] (double lo, double hi, double v) { return std::log (v / lo) / std::log (hi / lo); }, [step] (double lo, double hi, double v) { return jlimit (lo, hi, std::round (v / step) * step); } });
    else setRange (min, max, step);
    zero = min < 0 && max > 0 ? 0 : min; setDoubleClickReturnValue (true, def);
}
static int gestures = 0;
void Control::startedDragging() { gesture = ++gestures; }
void Control::valueChanged() { if (onEdit) onEdit (getValue(), isMouseButtonDown() ? "drag" + String (gesture) : "step" + getName()); }
void Control::mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w) { if (e.mods.isAltDown() || kind == Kind::fader) Slider::mouseWheelMove (e, w); else Component::mouseWheelMove (e, w); } // plain scrolling belongs to the panel

ParamRow::ParamRow (const String& n, double min, double max, double def, double step, const String& unit, bool log) : name (n)
{
    const int digits = step >= 1 ? 0 : step >= 0.1 ? 1 : 2; slider.setSpec (min, max, def, step, log); slider.setTitle (n); slider.setName (n); box.setTitle (n + " value"); box.setRange (min, max, digits, unit); addAndMakeVisible (slider); addAndMakeVisible (box);
    slider.onEdit = [this] (double v, const String& k) { box.setValue (v); if (onCommit) { if (! slider.isMouseButtonDown()) onCommit (v); } else if (onEdit) onEdit (v, k); };
    slider.onDragEnd = [this] { if (onCommit) onCommit (slider.getValue()); }; box.onValue = [this] (double v) { slider.setValue (v, dontSendNotification); if (onCommit) onCommit (v); else if (onEdit) onEdit (v, "typed" + name); };
}
void ParamRow::resized() { auto r = getLocalBounds(); r.removeFromLeft (labelWidth); box.setBounds (r.removeFromRight (76).withSizeKeepingCentre (76, 20)); slider.setBounds (r.withTrimmedRight (8)); }
void ParamRow::paint (Graphics& g) { g.setColour (col::dim); g.setFont (type()); g.drawText (name, getLocalBounds().removeFromLeft (labelWidth - 4), Justification::centredLeft, true); }

Segments::Segments (const StringArray& labels, const String& name)
{
    setTitle (name); for (int i = 0; i < labels.size(); ++i) { auto* b = buttons.add (new Button (labels[i], Button::Style::segment)); b->onClick = [this, i] { if (onPick) onPick (i); }; addAndMakeVisible (b); }
}
void Segments::show (int k) { for (int i = 0; i < buttons.size(); ++i) buttons[i]->on (i == k); }
void Segments::resized() { const int n = buttons.size(); for (int i = 0; i < n; ++i) { const int a = getWidth() * i / n, b = getWidth() * (i + 1) / n; buttons[i]->setBounds (a, 0, b - a + (i + 1 < n ? 1 : 0), getHeight()); } }

/* ---------- look and feel ---------- */
Look::Look()
{
    setDefaultSansSerifTypeface (face (regular)); const std::pair<int, Colour> all[] { { ResizableWindow::backgroundColourId, col::base }, { PopupMenu::backgroundColourId, col::raised }, { PopupMenu::textColourId, col::text }, { TextEditor::backgroundColourId, col::well }, { TextEditor::textColourId, col::skin }, { TextEditor::highlightColourId, col::brassDeep }, { TextEditor::highlightedTextColourId, col::skin }, { TextEditor::outlineColourId, col::line }, { TextEditor::focusedOutlineColourId, col::brass }, { CaretComponent::caretColourId, col::brass },
        { ComboBox::textColourId, col::text }, { Label::textColourId, col::text }, { ToggleButton::textColourId, col::text }, { TooltipWindow::backgroundColourId, col::raised }, { ListBox::backgroundColourId, col::well }, { ListBox::textColourId, col::text }, { ListBox::outlineColourId, col::line }, { ScrollBar::thumbColourId, Colour (0xff3d454a) }, { DocumentWindow::textColourId, col::text }, { TextButton::buttonColourId, col::raised }, { TextButton::textColourOffId, col::text }, { TableHeaderComponent::backgroundColourId, col::raised }, { TableHeaderComponent::textColourId, col::dim }, { TableHeaderComponent::outlineColourId, col::line } };
    for (auto& [id, c] : all) setColour (id, c);
}
Typeface::Ptr Look::getTypefaceForFont (const Font& f) { return f.getTypefaceName() == Font::getDefaultSansSerifFontName() ? face (f.isBold() ? semibold : regular) : LookAndFeel_V4::getTypefaceForFont (f); }

void Look::drawLinearSlider (Graphics& g, int x, int y, int w, int h, float pos, float, float, Slider::SliderStyle, Slider& s)
{
    auto* c = dynamic_cast<Control*> (&s); const bool on = s.isEnabled();
    if (s.isVertical())
    {
        const float cx = (float) x + (float) w / 2, unity = (float) s.getPositionOfValue (0); g.setColour (col::edge); g.fillRect (cx - 1, (float) y, 2.f, (float) h); g.setColour (col::faint); g.fillRect (cx - 8, unity, 16.f, 1.f);
        const Rectangle<float> cap (cx - 11, pos - 6, 22, 12); g.setColour (s.isMouseOverOrDragging() ? Colour (0xff6a757c) : Colour (0xff59636a)); g.fillRoundedRectangle (cap, 1.f); g.setColour (col::skin); g.fillRect (cap.withSizeKeepingCentre (22, 2)); return;
    }
    const float cy = (float) y + (float) h / 2, zero = (float) s.getPositionOfValue (c ? c->zero : s.getMinimum()); g.setColour (Colour (0xff434b50)); g.fillRect ((float) x, cy - 1, (float) w, 2.f); g.setColour (on ? col::brass : col::faint); g.fillRect (std::min (zero, pos), cy - 1, std::abs (pos - zero), 2.f); g.setColour (s.hasKeyboardFocus (false) ? col::brass : on ? col::skin : col::faint); g.fillRoundedRectangle (pos - 2.5f, cy - 6, 5, 12, 1.f);
}

/** A drumhead seen from above: iron centre, col::skin ring, and a col::brass arc for the value. */
void Look::drawRotarySlider (Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, Slider& s)
{
    const auto b = Rectangle<int> (x, y, w, h).toFloat().withSizeKeepingCentre ((float) std::min (w, h), (float) std::min (w, h)).reduced (2); const auto c = b.getCentre(); const float R = b.getWidth() / 2, a = a0 + pos * (a1 - a0); auto* k = dynamic_cast<Control*> (&s); const float z = a0 + (float) s.valueToProportionOfLength (k ? k->zero : s.getMinimum()) * (a1 - a0);
    Path track, value; track.addCentredArc (c.x, c.y, R, R, 0, a0, a1, true); g.setColour (s.hasKeyboardFocus (false) ? col::faint : Colour (0xff454e53)); g.strokePath (track, PathStrokeType (2)); if (std::abs (a - z) > 0.02f) { value.addCentredArc (c.x, c.y, R, R, 0, std::min (a, z), std::max (a, z), true); g.setColour (col::brass); g.strokePath (value, PathStrokeType (2.5f)); }
    const float r = R - 3.5f; g.setColour (Colour (0xffcbbfa5)); g.fillEllipse (Rectangle<float> (r * 2, r * 2).withCentre (c)); g.setColour (Colour (0xff17191a)); g.fillEllipse (Rectangle<float> (r * 1.24f, r * 1.24f).withCentre (c)); g.drawLine ({ c.getPointOnCircumference (r * 0.6f, a), c.getPointOnCircumference (r, a) }, 2);
}

void Look::drawComboBox (Graphics& g, int w, int h, bool, int, int, int, int, ComboBox& c)
{
    const Rectangle<float> r (0, 0, (float) w, (float) h); g.setColour (col::well); g.fillRoundedRectangle (r.reduced (0.5f), 2); g.setColour (c.hasKeyboardFocus (true) ? col::brass : c.isMouseOver (true) ? Colour (0xff4a5359) : col::line); g.drawRoundedRectangle (r.reduced (0.5f), 2, 1); Path p; const float x = (float) w - 13, y = (float) h / 2 - 1.5f; p.startNewSubPath (x - 3.5f, y - 1); p.lineTo (x, y + 2.5f); p.lineTo (x + 3.5f, y - 1); g.setColour (c.isEnabled() ? col::dim : col::faint); g.strokePath (p, PathStrokeType (1.5f));
}
void Look::positionComboBoxText (ComboBox& c, Label& l) { l.setBounds (4, 1, c.getWidth() - 24, c.getHeight() - 2); l.setFont (type()); }
void Look::drawPopupMenuBackground (Graphics& g, int w, int h) { g.fillAll (col::raised); g.setColour (Colour (0xff4a5359)); g.drawRect (0, 0, w, h); }
void Look::getIdealPopupMenuItemSize (const String& t, bool sep, int, int& w, int& h) { h = sep ? 7 : 25; w = sep ? 50 : textWidth (t, type()) + 40; }
void Look::drawPopupMenuItem (Graphics& g, const Rectangle<int>& area, bool sep, bool active, bool lit, bool ticked, bool sub, const String& t, const String& key, const Drawable*, const Colour* given)
{
    if (sep) { g.setColour (col::line); g.fillRect (area.reduced (6, 3)); return; } auto r = area.reduced (4, 0); if (lit && active) { g.setColour (col::brass); g.fillRoundedRectangle (r.toFloat(), 2); } g.setColour (! active ? col::faint : lit ? col::ink : given ? *given : col::text); g.setFont (type()); r.removeFromLeft (4);
    auto mark = r.removeFromLeft (14); if (ticked) g.fillEllipse (mark.toFloat().withSizeKeepingCentre (5, 5)); if (sub) { Path p; const auto a = r.removeFromRight (14).toFloat().getCentre(); p.addTriangle (a.x - 2, a.y - 4, a.x + 3, a.y, a.x - 2, a.y + 4); g.fillPath (p); }
    if (key.isNotEmpty()) { const auto c = ! active ? col::faint : lit ? col::ink : given ? *given : col::text; g.setColour (c.withMultipliedAlpha (0.6f)); g.drawText (key, r.removeFromRight (textWidth (key, type()) + 8), Justification::centredRight); g.setColour (c); } g.drawText (t, r, Justification::centredLeft, true);
}
void Look::drawToggleButton (Graphics& g, ToggleButton& b, bool over, bool)
{
    auto r = b.getLocalBounds(); const auto box = r.removeFromLeft (16).toFloat().withSizeKeepingCentre (14, 14); const bool on = b.getToggleState();
    if (b.getRadioGroupId() != 0) { g.setColour (col::well); g.fillEllipse (box); g.setColour (on || b.hasKeyboardFocus (false) ? col::brass : over ? Colour (0xff4a5359) : col::line); g.drawEllipse (box.reduced (0.5f), 1.5f); if (on) g.fillEllipse (box.reduced (4)); r.removeFromLeft (6); g.setColour (b.isEnabled() ? col::text : col::faint); g.setFont (type()); g.drawText (b.getButtonText(), r, Justification::centredLeft, true); return; }
    g.setColour (on ? col::brass : col::well); g.fillRoundedRectangle (box, 2); g.setColour (b.hasKeyboardFocus (false) ? col::brass : on ? col::brass : over ? Colour (0xff4a5359) : col::line); g.drawRoundedRectangle (box, 2, 1);
    if (on) { Path p; p.startNewSubPath (box.getX() + 3, box.getCentreY()); p.lineTo (box.getX() + 6, box.getBottom() - 3.5f); p.lineTo (box.getRight() - 2.5f, box.getY() + 3.5f); g.setColour (col::ink); g.strokePath (p, PathStrokeType (2)); } r.removeFromLeft (6); g.setColour (b.isEnabled() ? col::text : col::faint); g.setFont (type()); g.drawText (b.getButtonText(), r, Justification::centredLeft, true);
}
void Look::drawScrollbar (Graphics& g, ScrollBar&, int x, int y, int w, int h, bool vertical, int at, int size, bool over, bool down) { if (size <= 0) return; const auto r = vertical ? Rectangle<int> (x, at, w, size) : Rectangle<int> (at, y, size, h); g.setColour (Colour (over || down ? 0xff55605f : 0xff3d454a)); g.fillRoundedRectangle (r.toFloat().reduced (2), 3); }
void Look::fillTextEditorBackground (Graphics& g, int w, int h, TextEditor&) { g.setColour (col::well); g.fillRoundedRectangle (0, 0, (float) w, (float) h, 2); }
void Look::drawTextEditorOutline (Graphics& g, int w, int h, TextEditor& e) { if (dynamic_cast<Label*> (e.getParentComponent()) && ! e.hasKeyboardFocus (true)) return; g.setColour (e.hasKeyboardFocus (true) ? col::brass : col::line); g.drawRoundedRectangle (0.5f, 0.5f, (float) w - 1, (float) h - 1, 2, 1); }
Rectangle<int> Look::getTooltipBounds (const String& t, Point<int> p, Rectangle<int> area) { const int w = std::min (340, textWidth (t, type (12.5f)) + 18), lines = 1 + textWidth (t, type (12.5f)) / 322; return Rectangle<int> (p.x > area.getCentreX() ? p.x - w - 10 : p.x + 14, p.y > area.getCentreY() ? p.y - 10 - 18 * lines - 6 : p.y + 16, w, 18 * lines + 6).constrainedWithin (area); }
void Look::drawTooltip (Graphics& g, const String& t, int w, int h) { g.fillAll (col::raised); g.setColour (Colour (0xff4a5359)); g.drawRect (0, 0, w, h); g.setColour (col::skin); g.setFont (type (12.5f)); g.drawFittedText (t, 8, 2, w - 16, h - 4, Justification::centredLeft, 6, 1.f); }
void Look::drawLabel (Graphics& g, Label& l)
{
    const auto bg = l.findColour (Label::backgroundColourId); if (! bg.isTransparent()) { g.setColour (bg); g.fillRoundedRectangle (l.getLocalBounds().toFloat(), 2); if (l.isEditable() && l.isMouseOver()) { g.setColour (col::line); g.drawRoundedRectangle (l.getLocalBounds().toFloat().reduced (0.5f), 2, 1); } }
    if (l.isBeingEdited()) return; g.setColour (l.findColour (Label::textColourId).withMultipliedAlpha (l.isEnabled() ? 1.f : 0.5f)); g.setFont (l.getFont()); g.drawText (l.getText(), l.getBorderSize().subtractedFrom (l.getLocalBounds()), l.getJustificationType(), true);
}
void Look::drawLevelMeter (Graphics& g, int w, int h, float level) { const auto r = Rectangle<float> (0, (float) h / 2 - 3, (float) w, 6); g.setColour (col::well); g.fillRect (r); g.setColour (level > 0.95f ? col::red : col::green); g.fillRect (r.withWidth (r.getWidth() * jlimit (0.f, 1.f, std::sqrt (level)))); }
void Look::drawButtonBackground (Graphics& g, juce::Button& b, const Colour&, bool over, bool down) { const auto r = b.getLocalBounds().toFloat().reduced (0.5f); g.setColour (down ? col::well : over ? col::hover : col::raised); g.fillRoundedRectangle (r, 2); g.setColour (b.hasKeyboardFocus (false) ? col::brass : col::line); g.drawRoundedRectangle (r, 2, 1); }
} // namespace yosegi::ui
