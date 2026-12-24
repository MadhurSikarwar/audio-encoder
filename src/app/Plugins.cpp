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
}
Plugins::~Plugins() { closeAll(); }

int Plugins::scan (const Job& job)
{
    auto& vst3 = *formats.getFormat (0); const auto pedal = Folders::home().getChildFile ("plugin-scan.txt"); juce::PluginDirectoryScanner s (known, vst3, vst3.getDefaultLocationsToSearch(), true, pedal, true); String name;
    while (s.scanNextFile (true, name)) job.update (s.getProgress(), juce::File (name).getFileNameWithoutExtension()); if (auto xml = known.createXml()) xml->writeTo (listFile()); return known.getNumTypes();
}

Effect Plugins::effectFor (const juce::PluginDescription& d) { auto e = makeEffect (FxType::plugin); e.pluginName = d.name; if (auto x = d.createXml()) e.plugin = x->toString (juce::XmlElement::TextFormat().singleLine().withoutHeader()); return e; }

std::unique_ptr<Processor> Plugins::create (const Effect& e, double sr)
{
    juce::PluginDescription d; const auto xml = juce::parseXML (e.plugin); if (! xml || ! d.loadFromXml (*xml)) { lastError = e.pluginName + " has no plugin information"; return nullptr; }
    auto p = formats.createPluginInstance (d, sr, kBlock, lastError); if (! p) return nullptr;
    if (juce::MemoryBlock m; e.state.isNotEmpty() && m.fromBase64Encoding (e.state)) p->setStateInformation (m.getData(), (int) m.getSize());
    return std::make_unique<Hosted> (std::move (p), sr);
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
