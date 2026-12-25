#pragma once
#include "Session.h"

/** Pieces that several dialogs are made of. */
namespace yosegi
{
struct Text : juce::Component { Text (String t, juce::Colour c = ui::col::dim) : text (std::move (t)), colour (c) { setInterceptsMouseClicks (false, false); } String text; juce::Colour colour; void set (const String& t) { if (t != text) { text = t; repaint(); } } void paint (juce::Graphics& g) override { g.setColour (colour); g.setFont (ui::type()); g.drawFittedText (text, getLocalBounds(), juce::Justification::topLeft, 8, 1.f); } };
struct Heading : juce::Component { explicit Heading (String t) : text (std::move (t)) { setInterceptsMouseClicks (false, false); } String text; void paint (juce::Graphics& g) override { g.setColour (ui::col::skin); g.setFont (ui::type (13, ui::semibold)); g.drawText (text, getLocalBounds(), juce::Justification::bottomLeft); } };
struct Field : juce::TextEditor { explicit Field (const String& name) { setTitle (name); setFont (ui::type()); setIndents (6, 4); } };

/** The names in front of controls, which the dialog itself draws. */
using Labels = std::vector<std::pair<String, juce::Rectangle<int>>>;
/** Stacks labelled rows into a column. */
struct Column
{
    juce::Rectangle<int> r; int label = 92; Labels* labels = nullptr; void row (juce::Component& c, int h = 28) { c.setBounds (r.removeFromTop (h).reduced (0, 2)); } void field (juce::Component& c, int h = 28) { c.setBounds (r.removeFromTop (h).withTrimmedLeft (label).reduced (0, 2)); }
    /** A control with its name, unless it is hidden. */
    void put (const String& name, juce::Component& c, int h = 28) { if (! c.isVisible()) return; if (labels) labels->emplace_back (name, r.withHeight (h).withWidth (label)); field (c, h); }
};

/** Format, loudness and presets. The controls belong to the dialog, which places them. */
class SoundControls
{
public:
    /** With `ofFiles`, rate, depth and channels can also stay as they are in each file, and there is no video. */
    SoundControls (Session&, ExportSettings&, bool ofFiles); void addTo (juce::Component&); /** Runs after every change. */ std::function<void()> onChange;
    void change (const std::function<void()>&); void refresh(); void enable (bool); void placePreset (juce::Rectangle<int>); void placeFormat (Column&); void placeLoudness (Column&);
    bool fixedBitrate = true; /* false while something else decides about the bitrate */

private:
    Session& s; ExportSettings& set; const bool ofFiles; Text presetLabel { "Preset" }; ui::Choice preset { "Export preset" }, fileType { "File type" }, rate { "Sample rate" }, channels { "Channels" }, depth { "Bit depth" }, control { "Rate control" }, bitrate { "Bitrate" }, quality { "Quality" }, video { "Video size" }; ui::Button keep { "Save as preset" }, drop { "Delete" }; juce::ToggleButton dither, normalise { "Set integrated loudness" }, strict { "Strict peak ceiling" }; ui::NumberBox lufs, ceiling; std::vector<int> rates;
    ExportSettings fit (const ExportSettings&) const; void loadPresets(); void usePreset();
};

/** Title, artist and so on, written straight into the settings. */
class TagFields
{
public:
    TagFields (std::map<String, String>&, const String& hintForTitle, const String& hintForOthers = {}); void addTo (juce::Component&); void show (bool); void enable (bool on) { for (auto* f : fields) f->setEnabled (on); } void place (Column&, int h = 28);
    juce::OwnedArray<Field> fields;
};

/** A cover image, with buttons to choose and remove it. */
class CoverPicker : public juce::Component
{
public:
    explicit CoverPicker (String& path); std::function<void()> onChange; void refresh(); void resized() override; void paint (juce::Graphics&) override;

private:
    String& path; juce::Image image; juce::Rectangle<int> box; ui::Button choose { "Choose cover..." }, clear { "Remove", ui::Button::Style::quiet }; std::unique_ptr<juce::FileChooser> chooser; void pick (const String&);
};

/** A place to drop files on, with the app's mark where there is room for it. */
void paintDropZone (juce::Graphics&, juce::Rectangle<int>, bool over, const String& title, const String& note);

/** What to do about files that are already there. Nothing is written over without this question. */
class Existing : public juce::Component
{
public:
    enum Answer { replace, rename, skip }; Existing(); std::function<void (Answer)> onAnswer; void resized() override; int idealWidth() const;
    /** Looks once which of the files are there. Only those can be replaced by the answer, whatever turns up until then. */
    static std::vector<Target> look (const std::vector<juce::File>&);
    /** Says which files were there at that look. Empty when none was. */
    static String question (const std::vector<Target>&);
    /** The files that have turned up since, when the answer is to replace. They have to be asked about before anything is written. */
    static bool more (const std::vector<Target>&);
    /** The files as they are to be written. One that is left out becomes an empty name. `taken` tells about names that are not on the disk yet. */
    static std::vector<Target> answered (std::vector<Target>, Answer, const std::function<bool (const juce::File&)>& taken = {});
    /** The same name with the lowest number that is free. */
    static juce::File freeName (const juce::File&, const std::function<bool (const juce::File&)>& taken);

private:
    ui::Button replaceOld { "Replace" }, keepBoth { "Rename new" }, skipOld { "Skip" };
};
} // namespace yosegi
