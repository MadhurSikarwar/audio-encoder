// Installs and removes Yosegi for the current user. Nothing here needs administrator rights.
// Options: /quiet, /to <folder>, /noshortcuts, /noregistry, /remove
#include "app/Look.h"

using namespace yosegi::ui;
using juce::File; using juce::Graphics; using juce::String; using Just = juce::Justification;

namespace
{
const char* const uninstaller = "Remove Yosegi.exe"; const String keyRoot ("HKEY_CURRENT_USER\\Software\\"), uninstallKey (keyRoot + "Microsoft\\Windows\\CurrentVersion\\Uninstall\\Yosegi\\"), classes (keyRoot + "Classes\\");
File self() { return File::getSpecialLocation (File::currentExecutableFile); }
File defaultFolder() { return File::getSpecialLocation (File::windowsLocalAppData).getChildFile ("Programs").getChildFile ("Yosegi"); }
std::vector<File> links() { return { File::getSpecialLocation (File::userDesktopDirectory).getChildFile ("Yosegi.lnk"), File::getSpecialLocation (File::userApplicationDataDirectory).getChildFile ("Microsoft\\Windows\\Start Menu\\Programs\\Yosegi.lnk") }; }

struct Options { File to = defaultFolder(); bool quiet = false, shortcuts = true, registry = true, remove = false; };
Options read (const String& line)
{
    Options o; const auto a = juce::StringArray::fromTokens (line, " ", "\""); for (int i = 0; i < a.size(); ++i) { const auto v = a[i].unquoted(); if (v == "/quiet") o.quiet = true; else if (v == "/noshortcuts") o.shortcuts = false; else if (v == "/noregistry") o.registry = false; else if (v == "/remove") o.remove = true; else if (v == "/to" && i + 1 < a.size()) o.to = File (a[++i].unquoted()); } return o;
}

/** Position and length of the archive at the end of this program. */
std::pair<juce::int64, juce::int64> archive()
{
    juce::FileInputStream in (self()); if (! in.openedOk() || in.getTotalLength() < 32) return {}; in.setPosition (in.getTotalLength() - 16); const auto n = in.readInt64(); char mark[9] {}; in.read (mark, 8); return String (mark) == "YOSEGI01" && n > 0 && n < in.getTotalLength() - 16 ? std::pair { in.getTotalLength() - 16 - n, n } : std::pair<juce::int64, juce::int64>();
}

/** Returns an empty string, or what went wrong. */
String install (const Options& o)
{
    const auto [at, size] = archive(); if (size == 0) return "This copy of the installer is incomplete. Download it again."; juce::MemoryBlock data; { juce::FileInputStream in (self()); in.setPosition (at); if (in.readIntoMemoryBlock (data, size) != (size_t) size) return "The installer could not be read."; }
    const auto exe = o.to.getChildFile ("Yosegi.exe"); if (! o.to.createDirectory()) return "The folder could not be created: " + o.to.getFullPathName();
    // A program that is running cannot be replaced. Moving it aside first finds that out before anything has changed.
    const auto old = o.to.getChildFile ("Yosegi.old"); if (exe.existsAsFile()) { old.deleteFile(); juce::FileOutputStream probe (exe); if (! probe.openedOk()) return "Yosegi is still open. Close it and try again."; } juce::MemoryInputStream stream (data, false); juce::ZipFile zip (stream); if (zip.getNumEntries() == 0) return "The installer is damaged. Download it again.";
    const auto stage = o.to.getChildFile (".new"); stage.deleteRecursively(); if (const auto r = zip.uncompressTo (stage, true); r.failed()) { stage.deleteRecursively(); return r.getErrorMessage(); }
    for (auto& f : stage.findChildFiles (File::findFiles, true)) { const auto to = o.to.getChildFile (f.getRelativePathFrom (stage)); to.getParentDirectory().createDirectory(); if (! f.moveFileTo (to)) { stage.deleteRecursively(); return "This file could not be written: " + to.getFullPathName(); } } stage.deleteRecursively();
    const auto remover = o.to.getChildFile (uninstaller); { juce::MemoryBlock me; juce::FileInputStream in (self()); in.readIntoMemoryBlock (me, at); if (! remover.replaceWithData (me.getData(), me.getSize())) return "The uninstaller could not be written."; }
    if (o.shortcuts) for (auto& l : links()) { l.deleteFile(); if (! exe.createShortcut ("Yosegi audio mixer", l)) return "The shortcut could not be made: " + l.getFullPathName(); }
    if (o.registry)
    {
        using R = juce::WindowsRegistry; const auto path = exe.getFullPathName(), q = "\"" + remover.getFullPathName() + "\""; R::setValue (uninstallKey + "DisplayName", "Yosegi"); R::setValue (uninstallKey + "DisplayVersion", YOSEGI_VERSION); R::setValue (uninstallKey + "Publisher", "Yosegi"); R::setValue (uninstallKey + "DisplayIcon", path); R::setValue (uninstallKey + "InstallLocation", o.to.getFullPathName()); R::setValue (uninstallKey + "UninstallString", q + " /remove"); R::setValue (uninstallKey + "NoModify", (juce::uint32) 1); R::setValue (uninstallKey + "NoRepair", (juce::uint32) 1); R::setValue (uninstallKey + "EstimatedSize", (juce::uint32) (data.getSize() / 400));
        R::setValue (classes + ".yosegi\\", "Yosegi.Project"); R::setValue (classes + "Yosegi.Project\\", "Yosegi project"); R::setValue (classes + "Yosegi.Project\\DefaultIcon\\", path + ",0"); R::setValue (classes + "Yosegi.Project\\shell\\open\\command\\", "\"" + path + "\" \"%1\"");
    } return {};
}

/** Takes away what install put there, and nothing else. Projects, recordings and settings stay. */
String remove (const Options& o)
{
    const auto exe = o.to.getChildFile ("Yosegi.exe"); if (exe.existsAsFile()) { { juce::FileOutputStream probe (exe); if (! probe.openedOk()) return "Yosegi is still open. Close it and try again."; } if (! exe.deleteFile()) return "Yosegi could not be removed from " + o.to.getFullPathName(); }
    for (auto* n : { "helper\\separate.py", "helper\\setup.ps1", "Read me.md", uninstaller }) o.to.getChildFile (n).deleteFile(); for (auto& f : { o.to.getChildFile ("helper"), o.to }) if (f.isDirectory() && f.getNumberOfChildFiles (File::findFilesAndDirectories) == 0) f.deleteFile(); if (o.shortcuts) for (auto& l : links()) l.deleteFile();
    if (o.registry) { using R = juce::WindowsRegistry; R::deleteKey (uninstallKey.dropLastCharacters (1)); for (auto* k : { "Yosegi.Project\\shell\\open\\command", "Yosegi.Project\\shell\\open", "Yosegi.Project\\shell", "Yosegi.Project\\DefaultIcon", "Yosegi.Project", ".yosegi" }) R::deleteKey (classes + k); } return {};
}

class Page : public juce::Component
{
public:
    explicit Page (Options x) : o (std::move (x))
    {
        setSize (640, 420); for (auto* c : std::initializer_list<juce::Component*> { &go, &cancel, &where, &shortcuts }) addAndMakeVisible (c); shortcuts.setToggleState (o.shortcuts, juce::dontSendNotification); shortcuts.setVisible (! o.remove); where.setVisible (! o.remove); go.setButtonText (o.remove ? "Remove" : "Install"); cancel.onClick = [] { juce::JUCEApplication::quit(); };
        where.onClick = [this] { chooser = std::make_unique<juce::FileChooser> ("Install in", o.to.getParentDirectory()); chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this] (const juce::FileChooser& c) { if (c.getResult() != File()) { o.to = c.getResult().getFileName() == "Yosegi" ? c.getResult() : c.getResult().getChildFile ("Yosegi"); repaint(); } }); };
        go.onClick = [this] { if (done) { o.to.getChildFile ("Yosegi.exe").startAsProcess(); juce::JUCEApplication::quit(); return; } o.shortcuts = o.remove || shortcuts.getToggleState(); error = o.remove ? remove (o) : install (o); if (error.isEmpty()) { done = true; where.setVisible (false); shortcuts.setVisible (false); cancel.setButtonText ("Close"); if (o.remove) go.setVisible (false); else go.setButtonText ("Open Yosegi"); } repaint(); };
    }
    void resized() override { auto r = getLocalBounds().withTrimmedTop (180).reduced (40, 28); auto b = r.removeFromBottom (32); go.setBounds (b.removeFromRight (124)); b.removeFromRight (10); cancel.setBounds (b.removeFromRight (90)); shortcuts.setBounds (b.withHeight (30)); r.removeFromTop (64); where.setBounds (r.removeFromTop (26).removeFromRight (124)); }
    void paint (Graphics& g) override
    {
        g.fillAll (col::base); drawLid (g, getLocalBounds().removeFromTop (150).toFloat(), 0); const auto plate = juce::Rectangle<float> (180, 28, 280, 94); g.setColour (col::edge); g.fillPath (mitre (plate, 16)); auto w = wordmark (38); w.applyTransform (juce::AffineTransform::translation (plate.getCentreX() - w.getBounds().getWidth() / 2 - w.getBounds().getX(), plate.getCentreY() - 19)); g.setColour (col::skin); g.fillPath (w);
        auto r = getLocalBounds().withTrimmedTop (180).reduced (40, 0); g.setColour (col::skin); g.setFont (type (21, semibold)); g.drawText (done ? (o.remove ? "Yosegi was removed" : "Yosegi is ready") : o.remove ? "Remove Yosegi?" : "Record, mix and master, all on your own computer", r.removeFromTop (30), Just::centredLeft); g.setFont (type (14)); g.setColour (error.isEmpty() ? col::text : col::red.brighter (0.35f));
        g.drawFittedText (error.isNotEmpty() ? error : done ? (o.remove ? String ("Your projects, recordings and settings are still there.") : String ("On its first start it offers to add FFmpeg, which it needs to open and save files.")) : o.remove ? String ("Your projects, recordings and settings will stay.") : String ("For this user only, without administrator rights."), r.removeFromTop (44), Just::topLeft, 2, 1.f); if (! done && ! o.remove) { g.setColour (col::dim); g.setFont (type()); g.drawText (o.to.getFullPathName(), 40, where.getY(), getWidth() - 220, where.getHeight(), Just::centredLeft, true); }
    }

private:
    Options o; Button go { "Install", Button::Style::primary }, cancel { "Cancel" }, where { "Change folder..." }; juce::ToggleButton shortcuts { "Shortcuts on the desktop and in the Start menu" }; std::unique_ptr<juce::FileChooser> chooser; String error; bool done = false;
};

class SetupApp : public juce::JUCEApplication
{
public:
    const String getApplicationName() override { return "Yosegi Setup"; } const String getApplicationVersion() override { return YOSEGI_VERSION; }
    void initialise (const String& line) override
    {
        juce::LookAndFeel::setDefaultLookAndFeel (&look); auto o = read (line);
        if (o.remove)
        {
            // A program cannot delete itself, so the remover works from a copy in the temporary folder.
            if (! line.contains ("/to ")) o.to = self().getParentDirectory(); if (self().getFileName() == uninstaller) { const auto copy = File::getSpecialLocation (File::tempDirectory).getChildFile ("yosegi-remove-" + juce::Uuid().toString().substring (0, 8) + ".exe"); if (self().copyFileTo (copy)) { copy.startAsProcess ("/remove /to \"" + o.to.getFullPathName() + "\"" + (o.quiet ? " /quiet" : "") + (o.shortcuts ? "" : " /noshortcuts") + (o.registry ? "" : " /noregistry")); quit(); return; } }
        }
        if (o.quiet) { const auto e = o.remove ? remove (o) : install (o); if (e.isNotEmpty()) std::cerr << e << std::endl; setApplicationReturnValue (e.isEmpty() ? 0 : 1); quit(); return; }
        window = std::make_unique<Window> (o);
    }
    void shutdown() override { window.reset(); juce::LookAndFeel::setDefaultLookAndFeel (nullptr); }

private:
    struct Window : juce::DocumentWindow { explicit Window (const Options& o) : DocumentWindow ("Yosegi Setup", col::edge, closeButton) { setUsingNativeTitleBar (true); setContentOwned (new Page (o), true); setResizable (false, false); centreWithSize (getWidth(), getHeight()); setVisible (true); } void closeButtonPressed() override { juce::JUCEApplication::quit(); } };
    Look look; std::unique_ptr<Window> window;
};
} // namespace
START_JUCE_APPLICATION (SetupApp)
