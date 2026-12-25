#pragma once
#include "Jobs.h"
#include "core/Engine.h"
#include <juce_audio_processors/juce_audio_processors.h>

namespace yosegi
{
/** VST3 plugins: finding them, running them in the mix graph, showing their windows and keeping their settings.
    A plugin is a program that runs inside Yosegi. So only those are run that somebody let Yosegi find on this computer. A project says which plugin it wants, and what it says about the place of its file is not used. */
class Plugins : public PluginFactory
{
public:
    Plugins();
    ~Plugins() override;
    juce::KnownPluginList known;
    /** Looks through the standard folders. A plugin that crashes the scan is skipped the next time. */
    int scan (const Job&);
    std::unique_ptr<Processor> create (const Effect&, double sr) override;
    static Effect effectFor (const juce::PluginDescription&);
    /** The plugin on this computer that an effect asks for. Without one, lastError says why. */
    std::optional<juce::PluginDescription> find (const Effect&);
    /** Names of the plugins in a project that are not running. lastError then says why the last of them is not. */
    juce::StringArray missing (const Project&, const Engine&);
    /** Opens or brings forward the plugin's own window. False when it could not be loaded. */
    bool showWindow (const Effect&, Processor* live);
    void closeWindow (const String& effectId);
    void closeAll();
    static String stateOf (Processor* live);
    String lastError;

private:
    struct Window; juce::AudioPluginFormatManager formats; std::map<String, std::unique_ptr<Window>> windows;
    std::map<String, String> why; // the effects that could not be made
    juce::StringArray stopped; // those that Yosegi did not survive the last time
    static juce::File listFile() { return Folders::home().getChildFile ("plugins.xml"); } static juce::File loadingFile() { return Folders::home().getChildFile ("plugin-loading.txt"); } static juce::File stoppedFile() { return Folders::home().getChildFile ("plugins-stopped.txt"); }
};
} // namespace yosegi
