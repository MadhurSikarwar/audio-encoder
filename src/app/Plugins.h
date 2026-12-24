#pragma once
#include "Jobs.h"
#include "core/Engine.h"
#include <juce_audio_processors/juce_audio_processors.h>

namespace yosegi
{
/** VST3 plugins: finding them, running them in the mix graph, showing their windows and keeping their settings. */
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
    /** Opens or brings forward the plugin's own window. False when it could not be loaded. */
    bool showWindow (const Effect&, Processor* live);
    void closeWindow (const String& effectId);
    void closeAll();
    static String stateOf (Processor* live);
    String lastError;

private:
    struct Window; juce::AudioPluginFormatManager formats; std::map<String, std::unique_ptr<Window>> windows;
    juce::File listFile() const { return Folders::home().getChildFile ("plugins.xml"); }
};
} // namespace yosegi
