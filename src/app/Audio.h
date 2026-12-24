#pragma once
#include "Plugins.h"
#include "core/Player.h"
#include "core/Tempo.h"
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_formats/juce_audio_formats.h>

namespace yosegi
{
/** The sound card side: playback, monitoring, recording, metronome and previews. */
/** How the two channels relate: +1 is mono, 0 unrelated, and below 0 parts cancel when played in mono. */
struct StereoMeter
{
    static constexpr int size = 4096; std::vector<float> l = std::vector<float> (size), r = std::vector<float> (size); std::atomic<int64> written { 0 }; std::atomic<float> correlation { 0 }; std::atomic<bool> silent { true };
    void add (const float* L, const float* R, int n, double sr);

private:
    double lr = 0, ll = 0, rr = 0;
};

class Audio : private juce::AudioIODeviceCallback, private juce::Thread
{
public:
    explicit Audio (Plugins&);
    ~Audio() override;

    juce::AudioDeviceManager devices;
    /** Opens the saved or default output. Returns a message when there is none. */
    String open (); void saveSetup();
    /** Makes sure at least this many inputs are open. */
    String openInputs (int count);

    void sync (const Project&); // message thread, on every change
    Engine& engine() const { return *eng; }
    Player& player() const { return *play; }
    int64 heard() const { return play->heard(); }
    /** Samples the device adds between playing something and hearing it, at the project rate. */
    int64 deviceLatency() const;

    struct Take { String trackId; juce::File file; int64 start = 0; };
    bool startRecording (const Project&, const juce::File& folder); std::vector<Take> stopRecording(); bool recording() const { return rec; }
    float inputLevel (int channel) const { return channel < (int) inputPeaks.size() ? inputPeaks[(size_t) channel].load() : 0.f; }

    /** Plays a note on the instrument that is listening, as a keyboard would. Velocity 0 lets go. */
    void note (int pitch, int velocity);
    /** The track whose instrument hears the keyboard while it is selected. */
    void setKeyboardTrack (const String& id, bool listens); std::atomic<int> keysPlayed { 0 }; // counts notes that arrive, for the interface
    /** What was played during the last recording, by timeline position. */
    struct Performance { std::vector<TimedMessage> messages; int64 start = 0, end = 0; }; Performance takePerformance();

    void preview (const Source&); void stopPreview() { previewOn = false; } bool previewing() const { return previewOn; }
    std::atomic<bool> metronome { false }, mono { false };
    /** Plays this in place of the mix, at the same timeline position, while `on`. */
    void setReference (const Source*, double gainDb, bool on); StereoMeter stereo; Tap referenceTap;
    /** Clicks for this many frames, one per `beat`, and then starts playback on the next sample. */
    void countIn (int64 frames, double beat, int beatsInBar) { countBeat = beat; countBar = beatsInBar; counting = frames; } void cancelCount() { counting = 0; }
    /** Beats left before playback starts, or 0. */
    int beatsLeft() const { const auto n = counting.load(); return n > 0 ? (int) std::ceil ((double) n / countBeat) : 0; }
    /** Keeps the loop running while recording, so that each pass can become a take. */
    std::atomic<bool> loopTakes { false };
    /** One block at the project rate: transport, preview and metronome. The sound card calls this; tests call it without one. */
    void render (float* L, float* R, int n, Engine::Input);

private:
    struct Writer { Take take; int input; bool stereo; std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> out; };
    Plugins& plugins; std::unique_ptr<Engine> eng; std::unique_ptr<Player> play; std::mutex prefetchLock; double projectRate = 48000; std::atomic<double> deviceRate { 48000 }; juce::TimeSliceThread disk { "Yosegi recording" };
    std::vector<Writer> writers; std::atomic<bool> rec { false }; std::atomic<int64> recStart { 0 }; std::atomic<bool> recKnown { false }; std::array<std::atomic<float>, 32> inputPeaks {};
    std::shared_ptr<const PcmFile> previewFile, reference; std::atomic<double> referenceGain { 1 }; std::atomic<bool> referenceOn { false }; Smooth referenceMix { 0 }; std::atomic<bool> previewOn { false }; int64 previewPos = 0; std::shared_ptr<const TempoMap> tempo = std::make_shared<TempoMap>(); /* swapped under the callback lock */ double clickPhase = 1, clickHz = 1000; std::atomic<int64> counting { 0 }; std::atomic<double> countBeat { 24000 }; std::atomic<int> countBar { 4 }; void click (float* L, float* R);
    juce::MidiMessageCollector keys; juce::MidiBuffer arriving; std::array<MidiMessage, 256> live {}; int liveCount = 0; Performance performance; std::atomic<bool> recNotes { false }; String keyboardTrack; bool anyMonitor = false, keyboardListens = false; void updateMonitoring() { play->monitoring = anyMonitor || keyboardListens; }
    juce::WindowedSincInterpolator resample[2]; std::vector<float> feed[2]; int fed = 0;

    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const*, int, int, const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override; void audioDeviceStopped() override {} void run() override;
};
} // namespace yosegi
