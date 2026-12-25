#include "Shell.h"
#include <BinaryData.h>

#if JUCE_WINDOWS
 #pragma comment(lib, "dwmapi.lib")
extern "C" __declspec (dllimport) long __stdcall DwmSetWindowAttribute (void*, unsigned long, const void*, unsigned long);
#endif

namespace yosegi
{
class MainWindow : public juce::DocumentWindow
{
public:
    explicit MainWindow (Session& s) : DocumentWindow ("Yosegi", ui::col::edge, allButtons), shell (new Shell (s)), session (s)
    {
        setUsingNativeTitleBar (true); setIcon (juce::ImageCache::getFromMemory (BinaryData::icon_png, BinaryData::icon_pngSize)); shell->onTitle = [this] (const String& t) { setName (t + " - Yosegi"); }; setContentOwned (shell, false); setResizable (true, false); setResizeLimits (1060, 640, 10000, 10000); const auto& displays = juce::Desktop::getInstance().getDisplays(); auto room = [&] (juce::Rectangle<int> r) { auto* d = displays.getDisplayForRect (r); return d != nullptr ? d->userBounds.toNearestInt() : juce::Rectangle<int> (1540, 940); }; const auto area = room ({}); centreWithSize (std::min (1540, area.getWidth() * 92 / 100), std::min (940, area.getHeight() * 88 / 100));
        const auto saved = place().loadFileAsString(); const auto was = juce::Rectangle<int>::fromString (saved.trimCharactersAtStart ("fs ")), screen = room (was); const bool fits = ! was.isEmpty() && was.getWidth() <= screen.getWidth() && was.getHeight() <= screen.getHeight(); if (! fits || ! restoreWindowStateFromString (saved)) setFullScreen (true); setVisible (true); shell->onTitle (s.project().name); shell->grabKeyboardFocus(); darken();
    }
    ~MainWindow() override { place().replaceWithText (getWindowStateAsString()); }
    void closeButtonPressed() override { shell->whenSafe ([this] { session.clearAutosave(); juce::JUCEApplication::quit(); }); }
    Shell* shell;

private:
    Session& session;
    /** Makes the Windows title bar match the app. */
    void darken()
    {
       #if JUCE_WINDOWS
        const int dark = 1; const juce::uint32 bar = 0x001b212d; DwmSetWindowAttribute (getWindowHandle(), 20, &dark, sizeof (dark)); DwmSetWindowAttribute (getWindowHandle(), 35, &bar, sizeof (bar)); // the colour is blue, green, red
       #endif
    }
    static juce::File place() { return Folders::home().getChildFile ("window.txt"); }
};

class App : public juce::JUCEApplication
{
public:
    const String getApplicationName() override { return "Yosegi"; }
    const String getApplicationVersion() override { return YOSEGI_VERSION; }
    bool moreThanOneInstanceAllowed() override { return false; }
    void initialise (const String& args) override
    {
        juce::LookAndFeel::setDefaultLookAndFeel (&look); for (auto& f : Folders::cache ("bounces").findChildFiles (juce::File::findFiles, false)) f.deleteFile(); // temporary by definition; left over only after a crash
        session = std::make_unique<Session>(); window = std::make_unique<MainWindow> (*session); if (const auto e = session->audio.open(); e.isNotEmpty()) session->say (e, true, "Audio settings", [this] { session->openDialog ("audio", {}); });
        const juce::File f (args.unquoted()); if (args.isNotEmpty() && f.existsAsFile()) session->open (f); else if (! session->autosaves().empty()) session->openDialog ("recover", {}); else { try { toolPath ("ffmpeg"); toolPath ("ffprobe"); } catch (const std::exception&) { session->openDialog ("extras", {}); } }
    }
    void anotherInstanceStarted (const String& args) override { if (window) window->toFront (true); if (const juce::File f (args.unquoted()); args.isNotEmpty() && f.existsAsFile()) window->shell->open (f); }
    void systemRequestedQuit() override { if (window) window->closeButtonPressed(); else quit(); }
    void shutdown() override { window.reset(); session.reset(); juce::LookAndFeel::setDefaultLookAndFeel (nullptr); }

private:
    ui::Look look; std::unique_ptr<Session> session; std::unique_ptr<MainWindow> window;
};
} // namespace yosegi

START_JUCE_APPLICATION (yosegi::App)
