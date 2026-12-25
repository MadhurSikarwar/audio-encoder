#include "Plugins.h"
#include "Look.h"

namespace yosegi
{
namespace
{
class Hosted final : public Processor
{
public:
    Hosted (std::unique_ptr<juce::AudioPluginInstance> p, double sr) : plugin (std::move (p))
    {
        instrument = plugin->getPluginDescription().isInstrument; if (instrument) { auto l = plugin->getBusesLayout(); if (! l.outputBuses.isEmpty()) { l.outputBuses.getReference (0) = juce::AudioChannelSet::stereo(); plugin->setBusesLayout (l); } } else {
        plugin->enableAllBuses(); juce::AudioProcessor::BusesLayout stereo; stereo.inputBuses.add (juce::AudioChannelSet::stereo()); stereo.outputBuses.add (juce::AudioChannelSet::stereo()); plugin->setBusesLayout (stereo); }
        plugin->setRateAndBufferSizeDetails (sr, kBlock); plugin->prepareToPlay (sr, kBlock); delay = plugin->getLatencySamples(); channels = std::max ({ 2, plugin->getTotalNumInputChannels(), plugin->getTotalNumOutputChannels() }); space.setSize (channels, kBlock); notes.ensureSize (1 << 14);
    }
    ~Hosted() override { plugin->releaseResources(); }
    int latency() const override { return delay; }
    void update (const FxParams&) override {}
    void reset() override { plugin->reset(); notes.clear(); }
    void process (float* L, float* R, int n, const float*, const float*) override
    {
        for (int c = 0; c < channels; ++c) if (c < 2) space.copyFrom (c, 0, c ? R : L, n); else space.clear (c, 0, n);
        juce::AudioBuffer<float> part (space.getArrayOfWritePointers(), channels, n); plugin->processBlock (part, notes); notes.clear(); const int outs = plugin->getTotalNumOutputChannels(); const float *l = part.getReadPointer (0), *r = part.getReadPointer (outs > 1 ? 1 : 0);
        // A broken plugin must not be able to poison the whole mix.
        for (int i = 0; i < n; ++i) { L[i] = std::isfinite (l[i]) ? l[i] : 0.f; R[i] = std::isfinite (r[i]) ? r[i] : 0.f; }
    }
    bool generates() const override { return instrument; }
    void midi (const MidiBlock& b) override { for (int i = 0; i < b.count; ++i) { const auto& e = b.events[(size_t) i]; const juce::uint8 raw[] { e.status, e.a, e.b }; notes.addEvent (raw, e.status == 0xd0 ? 2 : 3, e.offset); } }
    void automate (int i, double v) override { if (auto* p = param (i)) p->setValue ((float) v); }
    int paramCount() const override { return plugin->getParameters().size(); }
    String paramName (int i) const override { auto* p = param (i); return p ? p->getName (60) : String(); }
    double paramValue (int i) const override { auto* p = param (i); return p ? p->getValue() : 0; }
    juce::AudioProcessorParameter* param (int i) const { return plugin->getParameters()[i]; }
    std::unique_ptr<juce::AudioPluginInstance> plugin;

private:
    bool instrument = false; int delay = 0, channels = 2; juce::AudioBuffer<float> space; juce::MidiBuffer notes;
};
} // namespace

struct Plugins::Window : juce::DocumentWindow
{
    Window (Plugins& p, const Effect& e, juce::AudioPluginInstance& i) : DocumentWindow (e.pluginName, ui::col::base, closeButton), owner (p), id (e.id)
    {
        setUsingNativeTitleBar (true); auto* ed = i.hasEditor() ? i.createEditorAndMakeActive() : nullptr; if (ed == nullptr) ed = new juce::GenericAudioProcessorEditor (i); setContentOwned (ed, true); setResizable (ed->isResizable(), false); centreWithSize (getWidth(), getHeight()); setAlwaysOnTop (true); setVisible (true);
    }
    ~Window() override { clearContentComponent(); }
    void closeButtonPressed() override { juce::MessageManager::callAsync ([o = &owner, i = id] { o->closeWindow (i); }); }
    Plugins& owner; String id;
};

Plugins::Plugins()
{
    formats.addFormat (std::make_unique<juce::VST3PluginFormat>()); if (auto xml = juce::parseXML (listFile())) known.recreateFromXml (*xml);
    // The name of a plugin is only still there when the program ended while that plugin was starting.
    stopped.addLines (stoppedFile().loadFileAsString()); if (const auto bad = loadingFile().loadFileAsString().trim(); bad.isNotEmpty()) { stopped.addIfNotAlreadyThere (bad); stoppedFile().replaceWithText (stopped.joinIntoString ("\n")); loadingFile().deleteFile(); }
}
Plugins::~Plugins() { closeAll(); }

int Plugins::scan (const Job& job)
{
    stopped.clear(); stoppedFile().deleteFile(); // whoever asks for plugins wants to try them again
    auto& vst3 = *formats.getFormat (0); const auto pedal = Folders::home().getChildFile ("plugin-scan.txt"); juce::PluginDirectoryScanner s (known, vst3, vst3.getDefaultLocationsToSearch(), true, pedal, true); String name;
    while (s.scanNextFile (true, name)) job.update (s.getProgress(), juce::File (name).getFileNameWithoutExtension()); if (auto xml = known.createXml()) xml->writeTo (listFile()); return known.getNumTypes();
}

Effect Plugins::effectFor (const juce::PluginDescription& d) { auto e = makeEffect (FxType::plugin); e.pluginName = d.name; if (auto x = d.createXml()) e.plugin = x->toString (juce::XmlElement::TextFormat().singleLine().withoutHeader()); return e; }

std::optional<juce::PluginDescription> Plugins::find (const Effect& e)
{
    auto no = [&] (const String& why) { lastError = (e.pluginName.isEmpty() ? String ("A plugin") : e.pluginName) + why; return std::nullopt; };
    juce::PluginDescription d; const auto xml = e.plugin.contains ("<!") ? nullptr : juce::parseXML (e.plugin); if (! xml || ! d.loadFromXml (*xml) || (d.uniqueId == 0 && d.deprecatedUid == 0)) return no (" has no plugin information");
    std::optional<juce::PluginDescription> r; for (auto& k : known.getTypes()) if (k.pluginFormatName == d.pluginFormatName && (d.uniqueId != 0 ? k.uniqueId == d.uniqueId : k.deprecatedUid == d.deprecatedUid)) if (! r || k.fileOrIdentifier == d.fileOrIdentifier) r = k;
    if (! r) return no (" has not been found on this computer"); if (! juce::File (r->fileOrIdentifier).exists()) return no (" is no longer where it was"); if (stopped.contains (r->createIdentifierString())) return no (" stopped Yosegi when it was started last time"); return r;
}
juce::StringArray Plugins::missing (const Project& p, const Engine& e)
{
    juce::StringArray r; auto look = [&] (const std::vector<Effect>& fx) { for (auto& x : fx) if (x.type == FxType::plugin && e.processor (x.id) == nullptr) { r.addIfNotAlreadyThere (x.pluginName.isEmpty() ? String ("A plugin without a name") : x.pluginName); if (const auto w = why.find (x.id); w != why.end()) lastError = w->second; } };
    look (p.master->effects); for (auto& t : p.tracks) { look (t->effects); for (auto& c : t->clips) look (c.effects); } return r;
}

std::unique_ptr<Processor> Plugins::create (const Effect& e, double sr)
{
    struct Remember { Plugins& p; const String& id; bool ok = false; ~Remember() { if (ok) p.why.erase (id); else p.why[id] = p.lastError; } } remember { *this, e.id };
    const auto d = find (e); if (! d) return nullptr; juce::MemoryBlock state; if (e.state.isNotEmpty() && ! pluginState (e.state, state)) { lastError = e.pluginName + " has settings that are damaged or too large"; return nullptr; }
    loadingFile().replaceWithText (d->createIdentifierString()); struct Survived { ~Survived() { loadingFile().deleteFile(); } } survived;
    try { auto p = formats.createPluginInstance (*d, sr, kBlock, lastError); if (! p) { lastError = e.pluginName + " could not be started (" + lastError + ")"; return nullptr; } if (state.getSize() > 0) p->setStateInformation (state.getData(), (int) state.getSize()); auto h = std::make_unique<Hosted> (std::move (p), sr); remember.ok = true; return h; }
    catch (...) { lastError = e.pluginName + " failed while it was starting"; return nullptr; }
}

bool Plugins::showWindow (const Effect& e, Processor* live)
{
    auto* h = dynamic_cast<Hosted*> (live); if (h == nullptr) return false;
    if (auto& w = windows[e.id]) w->toFront (true); else w = std::make_unique<Window> (*this, e, *h->plugin); return true;
}
void Plugins::closeWindow (const String& id) { windows.erase (id); }
void Plugins::closeAll() { windows.clear(); }
String Plugins::stateOf (Processor* live) { auto* h = dynamic_cast<Hosted*> (live); if (h == nullptr) return {}; juce::MemoryBlock m; h->plugin->getStateInformation (m); return m.toBase64Encoding(); }
} // namespace yosegi
