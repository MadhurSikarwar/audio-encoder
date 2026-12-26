#pragma once
#include "Plugins.h"
#include "core/Player.h"
#include "core/Realtime.h"
#include "core/Tempo.h"
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_formats/juce_audio_formats.h>

namespace yosegi
{
/** Hands a recording on to a writer that can be full. What did not fit becomes silence of the same length, so that everything after it keeps its place. */
struct Tape
{
    int64 total = 0, lost = 0, owed = 0;
    template <typename Write> void add (Write&& write, const float* const* in, int n)
    {
        static constexpr std::array<float, 512> none {}; const float* silence[] { none.data(), none.data() }; total += n;
        while (owed > 0) { const int m = (int) std::min<int64> (owed, (int64) none.size()); if (! write (silence, m)) break; owed -= m; } if (owed > 0 || ! write (in, n)) { owed += n; lost += n; }
    }
};

/** Takes a recording from the sound thread to its file. The sound thread never waits here and wakes nobody: the disk thread comes by itself every few milliseconds. JUCE has the same, but wakes its thread through a mutex. */
class DiskWriter : private juce::TimeSliceClient
{
public:
    DiskWriter (std::unique_ptr<juce::AudioFormatWriter> w, juce::TimeSliceThread& t, int frames) : writer (std::move (w)), thread (t), fifo (frames), space ((int) writer->getNumChannels(), frames) { space.clear(); thread.addTimeSliceClient (this); }
    ~DiskWriter() override { thread.removeTimeSliceClient (this); while (some()) {} }
    /** All of it or nothing. */
    bool write (const float* const* in, int n) { int a, na, b, nb; fifo.prepareToWrite (n, a, na, b, nb); if (na + nb < n) return false; for (int c = 0; c < space.getNumChannels(); ++c) { space.copyFrom (c, a, in[c], na); if (nb > 0) space.copyFrom (c, b, in[c] + na, nb); } fifo.finishedWrite (n); return true; }

private:
    std::unique_ptr<juce::AudioFormatWriter> writer; juce::TimeSliceThread& thread; juce::AbstractFifo fifo; juce::AudioBuffer<float> space;
    int useTimeSlice() override { return some() ? 0 : 8; }
    bool some() { int a, na, b, nb; fifo.prepareToRead (std::max (1, fifo.getTotalSize() / 4), a, na, b, nb); if (na + nb == 0) return false; if (na > 0) writer->writeFromAudioSampleBuffer (space, a, na); if (nb > 0) writer->writeFromAudioSampleBuffer (space, b, nb); fifo.finishedRead (na + nb); return true; }
};

/** The sound card side: playback, monitoring, recording, metronome and previews.
    The sound thread takes no lock of ours. What it needs lies in a Scene, which is never changed: a new one is handed over and the old one is freed on the thread of the window. JUCE's AudioDeviceManager holds a lock of its own around the callback, which other threads only take while a device is opened or closed. */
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

    /** `lost` is how many seconds could not be written. They are silent in the file, or missing at its end. */
    struct Take { String trackId; juce::File file; int64 start = 0; double lost = 0; };
    bool startRecording (const Project&, const juce::File& folder); std::vector<Take> stopRecording(); bool recording() const { return rec; } /** Samples of the running recording that could not be written so far. */ int64 lostFrames() const { return dropped; }
    float inputLevel (int channel) const { return channel < (int) inputPeaks.size() ? inputPeaks[(size_t) channel].load() : 0.f; }

    /** Plays a note on the instrument that is listening, as a keyboard would. Velocity 0 lets go. */
    void note (int pitch, int velocity);
    /** The track whose instrument hears the keyboard while it is selected. */
    void setKeyboardTrack (const String& id, bool listens); std::atomic<int> keysPlayed { 0 }; // counts notes that arrive, for the interface
    /** What was played during the last recording, by timeline position. */
    struct Performance { std::vector<TimedMessage> messages; int64 start = 0, end = 0; }; Performance takePerformance();

    /** Plays a recording on its own, or a stretch of it. */ void preview (const Source&, int64 from = 0, int64 to = -1); void stopPreview() { previewWanted = 0; } /** Lets go of the file as well, so that it can be deleted. */ void forgetPreview(); bool previewing() const { const int id = previewWanted; return id != 0 && previewEnded != id; } int64 previewFrame() const { return previewPos; }
    std::atomic<bool> metronome { false }, mono { false };
    /** Plays this in place of the mix, at the same timeline position, while `on`. */
    void setReference (const Source*, double gainDb, bool on); StereoMeter stereo; Tap referenceTap;
    /** Clicks for this many frames, one per `beat`, and then starts playback on the next sample. */
    void countIn (int64 frames, double beat, int beatsInBar) { countBeat = beat; countBar = beatsInBar; counting = frames; } void cancelCount() { counting = 0; }
    /** Beats left before playback starts, or 0. */
    int beatsLeft() const { const auto n = counting.load(); return n > 0 ? (int) std::ceil ((double) n / countBeat) : 0; }
    /** Keeps the loop running while recording, so that each pass can become a take. */
    std::atomic<bool> loopTakes { false };
    /** Starts measuring the loudness of the mix again. */
    void restartLoudness() { if (asking()) engine().loudness.restart = true; else engine().loudness.reset(); }

private:
    struct Writer { Take take; int input; bool stereo; std::unique_ptr<DiskWriter> out; Tape tape; };
    /** A recording that is going on. Only the sound thread touches it, until it is out of the scene again. */
    struct Recorder { std::vector<Writer> writers; Performance performance; bool notes = false; };
    struct Scene { Player* play = nullptr; double rate = 48000; std::shared_ptr<const TempoMap> tempo = std::make_shared<TempoMap>(); std::shared_ptr<const PcmFile> preview, reference; int64 previewFrom = 0, previewEnd = 0; int previewId = 0; std::shared_ptr<Recorder> recorder; };
    Handover<Scene> scenes; Scene wanted; /* as it was given last, for the thread of the window */ template <typename F> void change (F&& f) { f (wanted); scenes.give (std::make_unique<Scene> (wanted)); } void settle(); const Scene& adopt();
    std::atomic<juce::uint32> asked { 0 }, period { 0 }; /* when the sound card asked last, and for how many milliseconds */ bool asking() const { const auto t = asked.load(); return t != 0 && juce::Time::getMillisecondCounter() - t < 100 + 3 * period; }

    Plugins& plugins; std::unique_ptr<Engine> eng; std::unique_ptr<Player> play; std::mutex prefetchLock; double projectRate = 48000; std::atomic<double> deviceRate { 48000 }; std::atomic<int> outputDelay { 0 }; /* of the device, in its samples */ juce::TimeSliceThread disk { "Yosegi recording" };
    std::atomic<bool> rec { false }; std::atomic<int64> recStart { 0 }; std::atomic<bool> recKnown { false }; std::atomic<int64> dropped { 0 }; std::array<std::atomic<float>, 32> inputPeaks {}; Performance performance; /* of the last recording */
    std::atomic<double> referenceGain { 1 }; std::atomic<bool> referenceOn { false }; Smooth referenceMix { 0 }; std::atomic<int> previewWanted { 0 }, previewEnded { 0 }; int previews = 0; std::atomic<int64> previewPos { 0 }; double clickPhase = 1, clickHz = 1000, rate = 48000; /* of the scene that plays */ std::atomic<int64> counting { 0 }; std::atomic<double> countBeat { 24000 }; std::atomic<int> countBar { 4 }; void click (float* L, float* R);
    void render (const Scene&, float* L, float* R, int n, Engine::Input); // one block at the project rate: transport, preview and metronome
    struct Keys : juce::MidiInputCallback, KeyQueue { void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage&) override; double last = 0; } keys; void hearKeys (int n); std::array<MidiMessage, 256> live {}; int liveCount = 0; String keyboardTrack; bool anyMonitor = false, keyboardListens = false; void updateMonitoring() { play->monitoring = anyMonitor || keyboardListens; }
    juce::WindowedSincInterpolator resample[2]; std::vector<float> feed[2]; int fed = 0;
    std::array<juce::WindowedSincInterpolator, 32> bring; juce::AudioBuffer<float> mic, heardMic; int held = -1; const float* const* hearInput (const float* const* in, int channels, int n, int want); // the input at the rate of the project, for monitoring

    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const*, int, int, const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override; void audioDeviceStopped() override {} void run() override;
};
} // namespace yosegi
