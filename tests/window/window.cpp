// Uses the application the way a person does: imports, edits, listens, separates, exports, saves and recovers.
#include "app/Shell.h"
#include "core/Encode.h"
#include <chrono>
#include <iostream>

using namespace yosegi;
using juce::File; using juce::Point;

namespace
{
constexpr int SR = 48000; int passed = 0, failed = 0; std::unique_ptr<Session> session; std::unique_ptr<Shell> shell; File work, shots; const char* step = "";
struct Stop : std::runtime_error { using std::runtime_error::runtime_error; };

/** Runs something on the message thread and returns its result. */
template <typename F> auto gui (F f)
{
    using R = std::invoke_result_t<F>; juce::WaitableEvent done; if constexpr (std::is_void_v<R>) { juce::MessageManager::callAsync ([&] { f(); done.signal(); }); done.wait(); } else { std::optional<R> r; juce::MessageManager::callAsync ([&] { r.emplace (f()); done.signal(); }); done.wait(); return std::move (*r); }
}
void check (const String& what, bool ok, const String& info = {}) { (ok ? passed : failed)++; std::cout << (ok ? "ok   " : "FAIL ") << step << ": " << what << (info.isEmpty() ? String() : "  [" + info + "]") << std::endl; }
void rest (int ms) { juce::Thread::sleep (ms); }
void shot (const String& name) { gui ([&] { const auto im = shell->createComponentSnapshot (shell->getLocalBounds(), true, 1.25f); const auto f = shots.getChildFile (name + ".png"); f.deleteFile(); juce::FileOutputStream o (f); juce::PNGImageFormat().writeImageToStream (im, o); }); }
template <typename F> void until (const String& what, F f, int ms = 20000) { const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms; while (juce::Time::getMillisecondCounter() < end) { if (gui (f)) return; rest (25); } check (what, false, "timed out"); shot ("timeout-" + what.replaceCharacter (' ', '-')); throw Stop (("timed out: " + what).toStdString()); }
void idle (int ms = 90000) { rest (60); until ("jobs finish", [] { return session->jobs.active.empty(); }, ms); }
void drawn() { rest (120); until ("spectrogram is ready", [] { return ! shell->spectro.busy(); }); rest (150); until ("spectrogram is ready", [] { return ! shell->spectro.busy(); }); }

/* ---------- pointer and keys ---------- */
void send (juce::Component* c, int kind, Point<int> at, Point<int> down, juce::ModifierKeys m, int clicks, bool moved) { const auto t = juce::Time::getCurrentTime(); const juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), c->getLocalPoint (shell.get(), at).toFloat(), m, 0, 0, 0, 0, 0, c, c, t, c->getLocalPoint (shell.get(), down).toFloat(), t, clicks, moved); if (kind == 0) c->mouseDown (e); else if (kind == 1) c->mouseDrag (e); else if (kind == 2) c->mouseUp (e); else c->mouseDoubleClick (e); }
constexpr int left = juce::ModifierKeys::leftButtonModifier;
void drag (Point<int> a, Point<int> b, int mods = 0) { auto* c = gui ([=] { return shell->getComponentAt (a); }); const juce::ModifierKeys m (left | mods); gui ([=] { send (c, 0, a, a, m, 1, false); }); for (int i = 1; i <= 6; ++i) gui ([=] { send (c, 1, a + (b - a) * i / 6, a, m, 1, true); }); gui ([=] { send (c, 2, b, a, m, 1, true); }); }
void click (Point<int> p, int mods = 0) { gui ([=] { auto* c = shell->getComponentAt (p); const juce::ModifierKeys m (left | mods); send (c, 0, p, p, m, 1, false); send (c, 2, p, p, m, 1, false); }); }
void key (int code, int mods = 0, juce::juce_wchar ch = 0) { gui ([=] { shell->keyPressed (juce::KeyPress (code, juce::ModifierKeys (mods), ch ? ch : (juce::juce_wchar) code)); }); }
constexpr int ctrl = juce::ModifierKeys::ctrlModifier;
template <typename T> T* find (juce::Component* root, const String& title) { for (auto* c : root->getChildren()) { if (! c->isVisible()) continue; if (auto* t = dynamic_cast<T*> (c); t && (c->getTitle() == title || (dynamic_cast<juce::Button*> (c) && dynamic_cast<juce::Button*> (c)->getButtonText() == title))) return t; if (auto* t = find<T> (c, title)) return t; } return nullptr; }
/** Presses a button by its label. */
void press (const String& label, juce::Component* in = nullptr) { const bool ok = gui ([&] { auto* b = find<juce::Button> (in ? in : shell.get(), label); if (! b || ! b->isEnabled()) return false; if (b->onClick) { if (dynamic_cast<juce::ToggleButton*> (b)) b->setToggleState (! b->getToggleState(), juce::dontSendNotification); b->onClick(); } return true; }); if (! ok) { check ("button " + label, false, "not found or disabled"); throw Stop ("missing button"); } }
void typeInto (const String& box, double v) { const bool ok = gui ([&] { auto* b = find<ui::NumberBox> (shell.get(), box); if (b) { b->setText (String (v), juce::dontSendNotification); b->setText (b->format (v), juce::dontSendNotification); b->onValue (v); } return b != nullptr; }); if (! ok) { check ("field " + box, false, "not found"); throw Stop ("missing field"); } }

/** Position in the window of a time on a track, some way down it. */
Point<int> at (double sec, int track, double down = 0.5) { return gui ([=] { auto& c = shell->timeline.canvas; int y = track < 0 ? 12 : TimelineCanvas::top - c.scroll; const auto& t = session->project().tracks; for (int i = 0; i < track; ++i) y += t[(size_t) i]->height; if (track >= 0) y += (int) (t[(size_t) track]->height * down); return shell->getLocalPoint (&c, Point<int> ((int) std::lround (c.x (sec * SR)), y)); }); }
Point<int> spot (double sec, double hz) { return gui ([=] { auto* c = find<juce::Component> (&shell->spectro, "Spectrogram"); const auto& q = session->spectro; const auto& v = session->view; return shell->getLocalPoint (c, Point<int> ((int) std::lround ((sec * SR - v.start) / v.fpp), (int) ((1 - std::log (hz / q.low) / std::log (q.high / q.low)) * c->getHeight()))); }); }
double level (double sec, double hz) { return gui ([=] { double m = -300; for (int d = -1; d <= 1; ++d) if (const double v = shell->spectro.levelAt (sec * SR, hz + d * 12); std::isfinite (v)) m = std::max (m, v); return m; }); }
Clip clip (int track, int i = 0) { return gui ([=] { return session->project().tracks[(size_t) track]->clips[(size_t) i]; }); }
Project now() { return gui ([] { return session->project(); }); }

/** A sound card that exists only here. Whatever it plays comes back at its input after the delay it reports, like a microphone in front of the speaker. */
struct FakeCard : juce::AudioIODevice, juce::Thread
{
    static constexpr int block = 480, outDelay = 600, inDelay = 300; static inline double wantRate = SR; static inline std::atomic<float> top { 0 };
    FakeCard() : AudioIODevice ("Test card", "Test"), Thread ("test card") {} ~FakeCard() override { close(); }
    juce::StringArray getOutputChannelNames() override { return { "L", "R" }; } juce::StringArray getInputChannelNames() override { return { "1", "2" }; } juce::Array<double> getAvailableSampleRates() override { return { wantRate }; } juce::Array<int> getAvailableBufferSizes() override { return { block }; } int getDefaultBufferSize() override { return block; }
    String open (const juce::BigInteger& i, const juce::BigInteger& o, double, int) override { ins = i; outs = o; opened = true; return {}; } void close() override { stop(); opened = false; } bool isOpen() override { return opened; } void start (juce::AudioIODeviceCallback* c) override { stop(); client = c; if (c) { c->audioDeviceAboutToStart (this); startThread (Priority::high); } } void stop() override { stopThread (2000); if (auto* c = std::exchange (client, nullptr)) c->audioDeviceStopped(); } bool isPlaying() override { return client != nullptr; } String getLastError() override { return {}; }
    int getCurrentBufferSizeSamples() override { return block; } double getCurrentSampleRate() override { return wantRate; } int getCurrentBitDepth() override { return 32; } juce::BigInteger getActiveOutputChannels() const override { return outs; } juce::BigInteger getActiveInputChannels() const override { return ins; } int getOutputLatencyInSamples() override { return outDelay; } int getInputLatencyInSamples() override { return inDelay; }
    void run() override
    {
        constexpr int size = 1 << 14; std::vector<float> loop (size), L (block), R (block), I (block); int64 at = 0; auto next = std::chrono::steady_clock::now(); while (! threadShouldExit())
        {
            next += std::chrono::nanoseconds ((int64) (1e9 * block / wantRate)); for (int i = 0; i < block; ++i) I[(size_t) i] = loop[(size_t) ((at + i - outDelay - inDelay) & (size - 1))]; const float* in[] { I.data(), I.data() }; float* out[] { L.data(), R.data() }; client->audioDeviceIOCallbackWithContext (in, ins.countNumberOfSetBits(), out, 2, block, {});
            float m = top; for (int i = 0; i < block; ++i) { loop[(size_t) ((at + i) & (size - 1))] = L[(size_t) i]; m = std::max (m, std::abs (L[(size_t) i])); } top = m; at += block; std::this_thread::sleep_until (next);
        }
    }
    juce::BigInteger ins, outs; bool opened = false; juce::AudioIODeviceCallback* client = nullptr;
};
struct FakeType : juce::AudioIODeviceType { FakeType() : AudioIODeviceType ("Test") {} void scanForDevices() override {} juce::StringArray getDeviceNames (bool) const override { return { "Test card" }; } int getDefaultDeviceIndex (bool) const override { return 0; } int getIndexOfDevice (juce::AudioIODevice* d, bool) const override { return d ? 0 : -1; } bool hasSeparateInputsAndOutputs() const override { return true; } juce::AudioIODevice* createDevice (const String&, const String&) override { return new FakeCard; } };
float listen (int ms) { rest (120); FakeCard::top = 0; rest (ms); return FakeCard::top; }

/* ---------- recordings ---------- */
void ff (juce::StringArray a) { a.insert (0, toolPath ("ffmpeg")); a.insert (1, "-v"); a.insert (2, "error"); a.insert (3, "-y"); runTool (a, {}); }
File wav (const char* name, int ch, const std::function<double (double, int)>& f, double secs = 12) { const auto raw = work.getChildFile ("t.raw"), out = work.getChildFile (name); { PcmWriter w (raw); std::vector<float> x; for (int64 i = 0; i < (int64) (secs * SR); ++i) for (int c = 0; c < ch; ++c) x.push_back ((float) f ((double) i / SR, c)); w.write (x.data(), (int64) x.size()); w.finish(); } ff ({ "-f", "f32le", "-ar", "48000", "-ac", String (ch), "-i", raw.getFullPathName(), "-c:a", "pcm_s24le", out.getFullPathName() }); raw.deleteFile(); return out; }
File song, take, video, cover;
void makeRecordings()
{
    juce::Random r (5); auto n = [&r] { return r.nextDouble() * 2 - 1; }; const double p2 = 2 * pi;
    song = wav ("Song.wav", 2, [&] (double t, int c) { double s = 0; for (double f : { 220., 277.2, 329.6 }) s += std::sin (p2 * f * t + c) / 3 * 0.28; const double u = std::fmod (t, 0.5); return s + 0.4 * std::sin (p2 * (50 * u + 6 * (1 - std::exp (-u * 30)))) * std::exp (-u * 12) + (u > 0.25 ? n() * 0.06 * std::exp (-(u - 0.25) * 40) : 0); });
    take = wav ("Drum take.wav", 1, [&] (double t, int) { double s = 0; const std::pair<double, bool> hits[] { { 0, true }, { 0.25, false }, { 0.5, true }, { 0.625, false }, { 0.75, false }, { 1, true }, { 1.25, false }, { 1.5, false }, { 1.75, true } }; for (auto [a, low] : hits) { const double u = std::fmod (t, 2) - a; if (u < 0 || u > 0.45) continue; s += low ? std::sin (p2 * (82 * u + 3 * u * u)) * std::exp (-u * 9) * 0.6 : (std::sin (p2 * 440 * u) * 0.35 + std::sin (p2 * 880 * u) * 0.2) * std::exp (-u * 14) + n() * 0.25 * std::exp (-u * 160); } return s * 0.8 + (t > 4 && t < 6 ? 0.1 * std::sin (p2 * 3000 * t) : 0) + n() * 0.002; });
    cover = work.getChildFile ("cover.png"); ff ({ "-f", "lavfi", "-i", "color=c=0x7d3b2f:s=800x800", "-frames:v", "1", cover.getFullPathName() }); video = work.getChildFile ("Phone video.mp4"); ff ({ "-f", "lavfi", "-i", "testsrc=s=320x240:r=10:d=4", "-i", song.getFullPathName(), "-t", "4", "-c:v", "libx264", "-c:a", "aac", video.getFullPathName() });
}
void openShell() { gui ([] { session = std::make_unique<Session>(); session->audio.devices.addAudioDeviceType (std::make_unique<FakeType>()); const auto e = session->audio.open(); if (e.isNotEmpty()) std::cout << e << std::endl; shell = std::make_unique<Shell> (*session); const auto screen = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()->totalArea; shell->setBounds (screen.getRight() - 2, 40, 1500, 860); // a sliver stays on the screen, or Windows stops refreshing it
        shell->addToDesktop (juce::ComponentPeer::windowIsTemporary | juce::ComponentPeer::windowIgnoresKeyPresses); shell->setVisible (true); }); }
void closeShell() { gui ([] { shell.reset(); session.reset(); }); }

/* ---------- what is tested ---------- */
void import()
{
    shot ("00-empty"); gui ([] { shell->timeline.canvas.filesDropped ({ song.getFullPathName(), take.getFullPathName() }, 10, 60); }); until ("two tracks appear", [] { return session->project().tracks.size() == 2; }); gui ([] { shell->media.filesDropped ({ video.getFullPathName() }, 5, 5); }); until ("video is imported", [] { return session->project().media.size() == 3; }); idle();
    auto p = now(); if (p.tracks[0]->name != "Song") { gui ([] { session->moveTrack (session->project().tracks[1]->id, -1); }); p = now(); } check ("tracks are named after the files", p.tracks[0]->name == "Song" && p.tracks[1]->name == "Drum take"); bool vid = false; for (auto& [k, m] : p.media) vid |= m.kind == Media::Kind::video && std::abs (m.source.frames - 4 * SR) < 3000; check ("audio is taken out of the video", vid); press ("Fit"); rest (300); shot ("import");
}
void playback()
{
    key (juce::KeyPress::homeKey); key (juce::KeyPress::spaceKey); rest (1500); const double f = gui ([] { return (double) session->audio.heard(); }) / SR; check ("the playhead follows real time", f > 1 && f < 2.2, String (f, 2)); check ("sound comes out", listen (300) > 0.05f); shot ("playing"); const double l = gui ([] { return session->audio.engine().loudness.momentary.load(); }); check ("loudness is measured", l > -40 && l < 0, String (l, 1));
    press ("Mute Song"); press ("Mute Drum take"); check ("muting both tracks is silent", listen (300) < 1e-4f); key ('Z', ctrl); key ('Z', ctrl); check ("undo brings them back", listen (300) > 0.05f); key ('A'); const float dry = listen (400); key ('A'); check ("compare keeps playing", dry > 0.05f);
    key (juce::KeyPress::spaceKey); check ("stopping is silent", listen (300) < 1e-6f); click (at (6, -1)); check ("clicking the ruler seeks", std::abs (gui ([] { return session->audio.heard(); }) - 6 * SR) < 0.05 * SR);
    drag (at (1, -1), at (2, -1)); key ('L'); click (at (9, -1)); key (juce::KeyPress::spaceKey); rest (2600); const double q = gui ([] { return (double) session->audio.heard(); }) / SR; check ("playback stays inside the loop", q > 0.9 && q < 2.1, String (q, 2)); key (juce::KeyPress::spaceKey); key ('L'); gui ([] { session->preview (session->project().media.begin()->first); }); check ("a file can be previewed", listen (300) > 0.02f); gui ([] { session->preview (session->previewing); });
}
void editing()
{
    press ("Snap"); const auto len = clip (1).length; drag (at (2, 1), at (3, 1)); check ("dragging moves a clip", std::abs (clip (1).start - SR) < 0.05 * SR, String (clip (1).start)); key ('Z', ctrl); check ("undo restores it exactly", clip (1).start == 0); drag (at (0.01, 1), at (1, 1)); auto c = clip (1); check ("trimming keeps the audio in place", c.offset == c.start && std::abs (c.start - SR) < 0.06 * SR && c.length == len - c.offset, String (c.start)); key ('Z', ctrl);
    click (at (5, 1)); click (at (4, -1)); key ('S'); auto t = *now().tracks[1]; check ("split is sample accurate", t.clips.size() == 2 && t.clips[0].length + t.clips[1].length == len && t.clips[1].start == t.clips[0].length && t.clips[1].offset == t.clips[1].start); click (at (6, 1)); key ('D', ctrl); check ("duplicate adds a clip", now().tracks[1]->clips.size() == 3); key (juce::KeyPress::deleteKey); check ("delete removes it", now().tracks[1]->clips.size() == 2); for (int i = 0; i < 3; ++i) key ('Z', ctrl); check ("undo returns to one clip", now().tracks[1]->clips.size() == 1);
    click (at (5, 1)); drag (at (3, -1), at (8, -1)); press ("Crop"); c = clip (1); check ("crop keeps the selection", std::abs (c.length - 5 * SR) < 0.1 * SR && c.offset == c.start); key ('Z', ctrl); drag (at (0.02, 1, 0.06), at (1, 1, 0.06)); check ("the fade handle sets a fade", std::abs (clip (1).fadeIn - SR) < 0.1 * SR, String (clip (1).fadeIn)); key ('Z', ctrl); click (at (5, 1)); key ('C', ctrl); click (at (1, -1)); key ('V', ctrl); check ("copy and paste", now().tracks[1]->clips.size() == 2); key ('Z', ctrl);
    drag (at (3, 1), at (3, 0)); check ("a clip can move to another track", now().tracks[0]->clips.size() == 2 && now().tracks[1]->clips.empty()); key ('Z', ctrl); drag (at (3, 1), at (5, 1), juce::ModifierKeys::altModifier); check ("alt-drag copies", now().tracks[1]->clips.size() == 2); key ('Z', ctrl); key ('M'); key ('B'); check ("markers are added", now().markers.size() == 2); click (at (5, 1)); press ("Find beats"); until ("a tempo is found", [] { return session->project().bpm > 0; }); const double b = now().bpm; bool good = false; for (double m : { 60., 80., 120., 160., 240. }) good |= std::abs (b - m) < 3; check ("the tempo fits the strokes", good, String (b, 1));
    gui ([] { session->lanes[session->project().tracks[0]->id] = 1; session->notify (everything); }); drag (at (2, 0, 0.5), at (2, 0, 0.8)); click (at (4, 0, 0.3)); check ("automation points can be drawn", now().tracks[0]->volume.size() == 2 && now().tracks[0]->volume[0].value < -10); shot ("automation"); gui ([] { session->lanes.clear(); session->notify (everything); }); gui ([] { for (int i = 0; i < 40; ++i) session->zoom (0.7, 400); }); rest (200); check ("zooms in to single samples", gui ([] { return session->view.fpp < 0.1; })); shot ("samples"); press ("Fit"); press ("Snap");
}
void spectrogram()
{
    click (at (5, 1)); drawn(); shot ("spectrogram-clip"); const double tone = level (5.2, 3000), off = level (8.2, 3000); check ("a 3 kHz tone shows its true level", std::abs (tone + 20) < 1.5, String (tone, 1)); check ("and is absent elsewhere", off < -40, String (off, 1)); drag (spot (3.8, 3700), spot (6.2, 2500)); check ("dragging selects a region", gui ([] { return session->region && session->region->low > 2000 && session->region->high < 4200; })); rest (100); shot ("spectrogram-region");
    press ("Remove", &shell->spectro); until ("the edit is rendered", [] { return session->project().tracks[1]->clips[0].edits.size() == 1; }); drawn(); const double after = level (5.2, 3000), low = level (5.02, 90); check ("removing the region removes the tone", after < tone - 35, String (after, 1)); check ("the rest is untouched", low > -30, String (low, 1)); key ('A'); drawn(); check ("compare shows the original", std::abs (level (5.2, 3000) - tone) < 1.5); key ('A');
    for (auto* m : { "Track", "Master" }) { press (m, &shell->spectro); rest (400); drawn(); const double v = level (1.02, 90); check (String (m).toLowerCase() + " view shows audio", v > -40, String (v, 1)); shot ("spectrogram-" + String (m).toLowerCase()); } press ("Live", &shell->spectro); key (juce::KeyPress::homeKey); key (juce::KeyPress::spaceKey); rest (2500); shot ("spectrogram-live"); key (juce::KeyPress::spaceKey); press ("Clip", &shell->spectro);
}
void effects()
{
    click (at (5, 1)); const auto id = now().tracks[1]->id; gui ([&] { for (auto& p : factoryPresets()) if (p.name == "Balanced tabla cover") session->loadChain (id, p.effects); }); rest (200); check ("a preset fills the chain", now().tracks[1]->effects.size() == 5); shot ("effects");
    auto* eq = gui ([] { return find<juce::Component> (shell.get(), "Equaliser response"); }); if (! eq) throw Stop ("no EQ graph"); const auto band = now().tracks[1]->effects[0].bands[2]; auto pt = [&] (double f, double g) { return gui ([=] { return shell->getLocalPoint (eq, Point<int> ((int) std::lround (std::log (f / 20) / std::log (1000) * eq->getWidth()), (int) std::lround (90 - g / 24 * 82))); }); }; drag (pt (band.freq, band.gain), pt (1000, 9)); const auto n = now().tracks[1]->effects[0].bands[2]; check ("dragging an EQ point changes it", std::abs (n.freq - 1000) < 40 && std::abs (n.gain - 9) < 0.6, String (n.freq, 0) + " Hz, " + String (n.gain, 1) + " dB"); key ('Z', ctrl); check ("the whole drag is one undo step", now().tracks[1]->effects[0].bands[2].freq == band.freq);
    press ("Solo Drum take"); key (juce::KeyPress::homeKey); key (juce::KeyPress::spaceKey); rest (300); const float wet = listen (1900); press ("Bypass all"); rest (200); const float dry = listen (1900); check ("effects change the sound while playing", std::abs (gainToDb (wet / dry)) > 0.3, String (gainToDb (wet / dry), 1) + " dB"); shot ("effects-playing"); key (juce::KeyPress::spaceKey); press ("Turn all on"); press ("Solo Drum take"); gui ([&] { session->addEffect (id, makeEffect (FxType::denoise)); }); rest (150); press ("Learn from quiet parts"); until ("noise is learned", [] { const auto& e = session->project().tracks[1]->effects.back(); return e.noise && e.noise->size() > 100; });
    gui ([&] { session->saveChainPreset ("Mine", session->project().track (id)->effects); }); check ("a chain can be saved", gui ([] { return session->chainPresets().size() == 1 && session->chainPresets()[0].effects.size() == 6; })); key ('B', ctrl); check ("a bus can be added", now().tracks.size() == 3 && now().tracks[2]->kind == Track::Kind::bus); const auto bus = now().tracks[2]->id; gui ([&] { session->loadChain (bus, factoryPresets()[12].effects); session->editTrack (id, [&] (Track& t) { t.sends.push_back ({ bus, -6, false }); }); }); key (juce::KeyPress::homeKey); key (juce::KeyPress::spaceKey); rest (900); check ("the send reaches the bus", gui ([&] { return session->audio.engine().meter (bus)->rms[0].load(); }) > 1e-4f); shot ("mixer-bus"); key (juce::KeyPress::spaceKey); gui ([&] { session->removeTrack (bus); }); check ("removing a bus clears its sends", now().tracks[1]->sends.empty());
}
void clips()
{
    click (at (5, 1)); press ("Clip", &shell->inspector); rest (200); shot ("clip-panel"); const auto len = clip (1).length; typeInto ("Speed value", 80); until ("the new speed is rendered", [] { return session->project().tracks[1]->clips[0].speed == 0.8; }); check ("slower is longer", std::abs ((double) clip (1).length / (double) len - 1.25) < 0.002); typeInto ("Pitch value", -1.5); until ("the new pitch is rendered", [] { return session->project().tracks[1]->clips[0].semitones == -1.5; }); press ("Reversed"); until ("the clip is reversed", [] { return session->project().tracks[1]->clips[0].reversed; }); press ("Match to -18 LUFS"); until ("the level is matched", [] { return session->project().tracks[1]->clips[0].gainDb != 0; }); for (int i = 0; i < 4; ++i) key ('Z', ctrl); check ("undo returns to the original", clip (1).length == len && ! clip (1).reversed);
    press ("Track", &shell->inspector); rest (150); shot ("track-panel"); press ("Effects", &shell->inspector); click (at (5, 1)); press ("Align..."); rest (150); shot ("align-dialog"); press ("Align"); idle(); rest (100); check ("align says how it matched", gui ([] { for (auto& n : session->notices) if (n.text.startsWith ("Matched")) return true; return false; })); if (clip (1).start != 0 || clip (1).offset != 0) key ('Z', ctrl);
}
void separation()
{
    const auto id = clip (0).mediaId; gui ([&] { session->openDialog ("separate", id); }); until ("the model check finishes", [] { auto* b = find<ui::Button> (shell.get(), "Separate"); return b && b->isEnabled(); }, 60000); press ("Demucs 4"); rest (100); shot ("separate-dialog"); press ("Separate"); until ("the stems arrive", [] { return session->project().tracks.size() == 6; }, 150000); const auto p = now(); int stems = 0; bool muted = false; for (auto& [k, m] : p.media) stems += m.kind == Media::Kind::stem; for (auto& t : p.tracks) muted |= t->name == "Song" && t->mute; check ("four stems are on tracks and the song is muted", stems == 4 && muted); rest (400); shot ("stems");
}
void recording()
{
    // The mix is played, picked up again by the "microphone" and must land exactly where it was heard, whatever delay effects and sound card add.
    gui ([] { session->editTrack ("master", [] (Track& t) { t.effects = { makeEffect (FxType::limiter, { { "ceiling", 0 } }) }; }); }); for (double rate : { 48000.0, 44100.0 })
    {
        if (rate != SR) { FakeCard::wantRate = rate; gui ([] { auto s = session->audio.devices.getAudioDeviceSetup(); session->audio.devices.closeAudioDevice(); s.sampleRate = 0; session->audio.devices.setAudioDeviceSetup (s, true); }); } const String at = " at " + String (rate / 1000, 1) + " kHz"; key ('T', ctrl); const auto id = now().tracks.back()->id; gui ([&] { session->setArmed (id, true); }); check ("a track can be armed" + at, gui ([&] { return session->project().track (id)->armed; }));
        gui ([] { session->seek (SR); }); rest (100); key ('R'); rest (3000); if (rate == SR) shot ("recording"); key ('R'); until ("the take is saved" + at, [&] { return ! session->project().track (id)->clips.empty(); }); idle(); const auto p = now(); const auto c = p.track (id)->clips[0]; check ("it is as long as the take" + at, c.length > 2.6 * SR && c.length < 3.4 * SR, String ((double) c.length / SR, 2)); check ("the recording is kept as a file" + at, File (p.media.at (c.mediaId).originalPath).existsAsFile());
        Project mix = p; mix.tracks.pop_back(); std::vector<float> want; Render r (mix); r.run (c.start, c.end(), [&] (const float* x, int64 n) { for (int64 i = 0; i < n; i += 2) want.push_back (x[i]); }); std::vector<float> got (want.size()), other (want.size()); PcmFile::open (c.source)->read (c.offset, (int) got.size(), got.data(), other.data()); double best = -1, energy = 0; int shift = 0; for (int d = -40; d <= 40; ++d) { double v = 0; for (int i = 4000; i < 100000; ++i) v += (double) want[(size_t) i] * got[(size_t) (i + d)]; if (v > best) { best = v; shift = d; } } for (int i = 4000; i < 100000; ++i) energy += juce::square ((double) want[(size_t) i]); check ("it lines up with what was heard" + at, std::abs (shift) <= (rate == SR ? 0 : 3) && best > energy * 0.9, String (shift) + " samples, match " + String (best / energy, 3) + ", levels " + String (gainToDb (std::sqrt (energy / 96000)), 1) + " and " + String (gainToDb (*std::max_element (got.begin(), got.end())), 1) + " dB, from " + String (c.start) + " offset " + String (c.offset)); gui ([&] { File (session->project().media.at (c.mediaId).originalPath).deleteFile(); session->removeTrack (id); });
    }
    for (int i = 0; i < 2; ++i) gui ([i] { session->editTrack (session->project().tracks[(size_t) i]->id, [] (Track& t) { t.mute = true; }); }); gui ([] { session->edit ([] (Project& p) { p.bpm = 120; }); session->audio.metronome = true; }); key (juce::KeyPress::homeKey); key (juce::KeyPress::spaceKey); check ("the metronome clicks", listen (1200) > 0.05f); key (juce::KeyPress::spaceKey); gui ([] { session->audio.metronome = false; });
}
void pluginsTest()
{
    const File vst (YOSEGI_TEST_PLUGIN); check ("the test plugin was built", vst.exists()); juce::OwnedArray<juce::PluginDescription> found; gui ([&] { juce::VST3PluginFormat f; session->plugins.known.scanAndAddFile (vst.getFullPathName(), true, found, f); }); check ("it is found", found.size() == 1, found.isEmpty() ? String() : found[0]->name); if (found.isEmpty()) return; const auto id = now().tracks[0]->id; const auto e = Plugins::effectFor (*found[0]); click (at (5, 0)); gui ([&] { session->editTrack (id, [] (Track& t) { t.effects.clear(); }); session->addEffect (id, e); }); check ("it loads", gui ([&] { return session->audio.engine().processor (e.id) != nullptr; })); check ("its delay is compensated", gui ([] { return session->audio.engine().latency(); }) >= 100); shot ("plugin");
    gui ([&] { for (auto& t : session->project().tracks) if (t->id != id) session->editTrack (t->id, [] (Track& q) { q.mute = true; }); session->editTrack (id, [] (Track& q) { q.mute = false; }); }); key (juce::KeyPress::homeKey); key (juce::KeyPress::spaceKey); rest (200); const float wet = listen (900); gui ([&] { session->editEffect (id, e.id, [] (Effect& q) { q.bypass = true; }); }); rest (100); const float dry = listen (900); key (juce::KeyPress::spaceKey); check ("it changes the sound", std::abs (gainToDb (wet / dry) + 12) < 1.5, String (gainToDb (wet / dry), 1) + " dB"); gui ([&] { session->editEffect (id, e.id, [] (Effect& q) { q.bypass = false; }); }); check ("its window opens", gui ([&] { return session->plugins.showWindow (e, session->audio.engine().processor (e.id)); })); rest (200);
    const auto f = work.getChildFile ("plugin.yosegi"); gui ([&] { session->save (f); session->newProject(); session->open (f); }); until ("the project reopens", [] { return ! session->project().tracks.empty(); }); check ("its settings are saved", gui ([&] { const auto* t = session->project().track (id); return t && t->effects.size() == 1 && t->effects[0].state.isNotEmpty() && session->audio.engine().processor (t->effects[0].id) != nullptr; }));
}
struct Out { Probe p; double lufs = 0, peak = 0; };
Out look (const File& f) { Out o { probe (f) }; juce::ChildProcess c; c.start (juce::StringArray { toolPath ("ffmpeg"), "-hide_banner", "-nostdin", "-i", f.getFullPathName(), "-af", "ebur128=peak=true", "-f", "null", "-" }); const auto s = c.readAllProcessOutput().fromLastOccurrenceOf ("Summary", false, false); o.lufs = s.fromFirstOccurrenceOf ("I:", false, false).getDoubleValue(); o.peak = s.fromFirstOccurrenceOf ("Peak:", false, false).getDoubleValue(); return o; }
void exporting()
{
    gui ([] { session->edit ([] (Project& p) { p.exporting.cover = cover.getFullPathName(); p.exporting.tags["artist"] = "Tester"; }); }); struct Case { const char *file, *preset, *codec; double lufs; };
    for (auto [file, preset, codec, lufs] : { Case { "mix.wav", "Broadcast, WAV at -23 LUFS", "pcm_s24le", -23 }, { "mix.flac", "Streaming upload, FLAC at -14 LUFS", "flac", -14 }, { "mix.mp3", "Podcast, MP3 192 at -16 LUFS", "mp3", -16 }, { "mix.opus", "Small file, Opus 128", "opus", 0 }, { "mix.mp4", "YouTube video at -14 LUFS", "aac", -14 } })
    {
        const auto f = work.getChildFile (file); press ("Export"); rest (100); const bool found = gui ([&] { auto* c = find<ui::Choice> (shell.get(), "Export preset"); for (int i = 0; i < c->getNumItems(); ++i) if (c->getItemText (i) == preset) { c->show (i); c->onChange(); return true; } return false; }); check (String ("preset ") + preset, found); if (String (file) == "mix.mp4") shot ("export-video");
        gui ([&] { shell->dialog()->runTo (f); }); rest (300); if (String (file) == "mix.wav") shot ("export-running"); idle(); rest (100); if (String (file) == "mix.wav") shot ("export-done"); gui ([] { shell->closeDialog(); }); if (! f.existsAsFile()) { check (file, false, "not written"); continue; } const auto o = look (f); check (file, o.p.info.codec == codec && (lufs == 0 || std::abs (o.lufs - lufs) < 0.6) && (lufs == 0 || o.peak < -0.5), o.p.info.codec + ", " + String (o.lufs, 1) + " LUFS, peak " + String (o.peak, 1));
    }
    const auto f = work.getChildFile ("take only.wav"); gui ([&] { session->edit ([] (Project& p) { p.exporting.format = "wav"; }); session->openDialog ("export", "track:" + session->project().tracks.back()->id); shell->dialog()->runTo (f); }); idle(); gui ([] { shell->closeDialog(); }); check ("one track can be exported", f.existsAsFile() && probe (f).info.duration > 11);
}
void project()
{
    const auto f = work.getChildFile ("My mix.yosegi"); gui ([&] { session->save (f); }); check ("saving writes the file and clears the change mark", f.existsAsFile() && gui ([] { return ! session->dirty(); })); auto strip = [] { return gui ([] { return juce::JSON::toString (toVar (session->project())["tracks"]) + juce::JSON::toString (toVar (session->project())["markers"]); }); }; const auto before = strip(); gui ([] { session->newProject(); }); check ("a new project is empty", now().tracks.empty()); gui ([&] { session->open (f); }); until ("the project opens", [] { return ! session->project().tracks.empty(); }); check ("everything comes back", strip() == before);
    gui ([] { for (auto& t : session->project().tracks) if (t->name == "Drum take" && t->mute) session->editTrack (t->id, [] (Track& q) { q.mute = false; }); }); press ("Mute Drum take"); until ("a recovery copy is written", [] { return ! session->autosaves().empty(); }, 12000); closeShell(); openShell(); check ("the recovery copy is found after a crash", gui ([] { return session->autosaves().size() == 1; })); gui ([] { session->openDialog ("recover", {}); }); rest (100); shot ("recover-dialog"); press ("Recover"); until ("the work is recovered", [] { return ! session->project().tracks.empty(); }); const auto p = now(); bool muted = false; for (auto& t : p.tracks) muted |= t->name == "Drum take" && t->mute; check ("the unsaved change survived", muted && gui ([] { return session->dirty(); }));
    gui ([] { session->openDialog ("shortcuts", {}); }); rest (80); shot ("shortcuts"); gui ([] { shell->closeDialog(); }); gui ([] { shell->whenSafe ([] {}); }); rest (80); shot ("save-question"); gui ([] { shell->closeDialog(); });
}
} // namespace

int main (int argc, char** argv)
{
    const String only = argc > 1 ? argv[1] : ""; work = File::getSpecialLocation (File::tempDirectory).getChildFile ("yosegi-window-" + String (juce::Time::getHighResolutionTicks())); work.createDirectory(); shots = File::getCurrentWorkingDirectory().getChildFile ("window-output"); shots.createDirectory(); _putenv_s ("YOSEGI_HOME", work.getChildFile ("home").getFullPathName().toRawUTF8());
    juce::ScopedJuceInitialiser_GUI init; ui::Look look; juce::LookAndFeel::setDefaultLookAndFeel (&look);
    std::thread tester ([&]
    {
        try
        {
            makeRecordings(); openShell(); const std::pair<const char*, void (*)()> all[] { { "import", import }, { "playback", playback }, { "editing", editing }, { "spectrogram", spectrogram }, { "effects", effects }, { "clips", clips }, { "separation", separation }, { "exporting", exporting }, { "recording", recording }, { "plugins", pluginsTest }, { "project", project } };
            for (auto& [n, f] : all) if (only.isEmpty() || String (n) == "import" || juce::StringArray::fromTokens (only, ",", {}).contains (n)) { step = n; const auto t = juce::Time::getMillisecondCounter(); f(); std::cout << "     " << n << " took " << (juce::Time::getMillisecondCounter() - t) / 1000.0 << " s" << std::endl; }
            check ("no error messages were left over", gui ([] { for (auto& n : session->notices) if (n.error) { std::cout << "     " << n.text << std::endl; return false; } return true; }));
        }
        catch (const std::exception& e) { ++failed; std::cout << "FAIL " << step << " stopped: " << e.what() << std::endl; if (shell) shot (String ("failure-") + step); }
        closeShell(); juce::MessageManager::callAsync ([] { juce::MessageManager::getInstance()->stopDispatchLoop(); });
    });
    juce::MessageManager::getInstance()->runDispatchLoop(); tester.join(); juce::LookAndFeel::setDefaultLookAndFeel (nullptr); work.deleteRecursively(); std::cout << passed << " passed, " << failed << " failed" << std::endl; return failed ? 1 : 0;
}
