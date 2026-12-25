#pragma once
#include "Fx.h"
#include "Loudness.h"
#include "Pcm.h"

namespace yosegi
{
/** Reads the settings of a plugin from a project. False when they are damaged or take more than 64 MB, before any room is made for them. */
bool pluginState (const String& base64, juce::MemoryBlock&);

/** Creates hosted plugins. Called on the message thread only. */
struct PluginFactory
{
    virtual ~PluginFactory() = default;
    /** Null when it cannot be made. The effect then lets the sound through as it is. */
    virtual std::unique_ptr<Processor> create (const Effect&, double sr) = 0;
};

/** Level of one channel strip, written by the audio thread and read by the interface. */
struct Meter
{
    std::array<std::atomic<float>, 2> peak { 0.f, 0.f }, rms { 0.f, 0.f };
    std::atomic<bool> clipped { false };
    void add (const float* L, const float* R, int n, double sr);
    void silence() { for (auto& p : peak) p = 0; for (auto& r : rms) r = 0; }
};

/** The most recent output of one strip, for spectrum displays. */
struct Tap
{
    static constexpr int size = 1 << 16;
    std::vector<float> data = std::vector<float> (size); std::atomic<int64> written { 0 };
    void add (const float* L, const float* R, int n);
    void latest (float* dest, int n) const;
};

/** Gain of a clip at a frame counted from its start, including fades but not gainDb. */
double fadeGain (const Clip&, int64 frame);

/** What arrives from the sound card and the keyboard for one block. Not inside Engine, because a class cannot use the defaults of one within it before it is complete, and only some compilers let that pass. */
struct EngineInput { const float* const* channels = nullptr; int count = 0; const MidiMessage* midi = nullptr; int midiCount = 0, midiBase = 0; /* added to offsets that count from an earlier point */ };

/** The mix graph: clips to tracks to buses to the master, with sends, sidechains and latency compensation.
    setProject may be called at any time from one thread while another calls process. */
class Engine
{
public:
    Engine (double sampleRate, PluginFactory* = nullptr);
    ~Engine();

    /** Renders this strip instead of the master, even if it is muted. Set before setProject. */
    void setTarget (const String& id) { target = id; }
    void setProject (const Project&);
    /** Lets the next setProject try again to make the plugins that could not be made. */
    void retryPlugins();
    /** Delay in samples between timeline position and output. */
    int latency() const { return totalLatency; }

    using Input = EngineInput;
    /** Renders n <= kBlock frames from pos. With rolling false only live inputs and tails are heard. */
    void process (int64 pos, int n, float* L, float* R, bool rolling = true, Input in = {});
    /** Clears tails and jumps parameters to their targets. Audio thread. */
    void reset();
    /** Loads audio ahead of a position. Any thread except the audio thread. */
    void prefetch (int64 pos, int64 n) const;

    std::atomic<bool> original { false }; // unprocessed audio with the same timing
    LoudnessMeter loudness;
    Tap masterTap, trackTap;
    std::atomic<juce::uint32> tapHash { 0 }; // which strip feeds trackTap
    std::atomic<juce::uint32> midiHash { 0 }; // which instrument hears the keyboard, besides those that are armed
    static juce::uint32 hash (const String& id) { return (juce::uint32) id.hashCode(); }

    /** For the interface. Null when the strip or effect does not exist. */
    Meter* meter (const String& stripId) const;
    float reduction (const String& effectId) const;
    Processor* processor (const String& effectId) const;
    const double sr;

private:
    struct Slot; struct Node; struct Plan; struct Edge; struct ClipPlan; struct SlotPlan; struct NodePlan;
    PluginFactory* factory; String target = "master";
    std::map<String, std::shared_ptr<Slot>> slots; std::map<String, std::shared_ptr<Node>> nodes; std::map<String, std::shared_ptr<DelayLine>> delays; std::map<String, std::shared_ptr<bool>> running;
    std::atomic<Plan*> pending { nullptr }; Plan* current = nullptr; std::array<std::atomic<Plan*>, 8> retired {}; std::atomic<int> totalLatency { 0 };
    std::shared_ptr<const std::vector<ClipPlan>> clipsForPrefetch; mutable juce::CriticalSection prefetchLock;
    void collect(); void takePlan(); void run (NodePlan&, int64 pos, int n, bool rolling, bool dry, Input); void gather (NodePlan&, int64 pos, int n, bool rolling, Input);
    std::shared_ptr<DelayLine> delayFor (const String& key, int length, std::map<String, std::shared_ptr<DelayLine>>& keep);
};
} // namespace yosegi
