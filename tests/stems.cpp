#include "Helpers.h"
#include "core/Separate.h"
#include "core/Spectral.h"
#include <atomic>
#include <thread>
#include <windows.h>
#include <psapi.h>

using namespace yosegi;
using namespace yosegi::test;
using juce::File;

/** What was made from a recording has to belong to it. */
namespace
{
void that (bool ok, const String& what, const String& info, int line) { yosegi::test::check (ok, what.toRawUTF8(), __FILE__, line, info.toStdString()); }
String whyNot (const std::function<void()>& f) { try { f(); } catch (const Cancelled&) { return "cancelled"; } catch (const std::exception& e) { return String::fromUTF8 (e.what()); } return {}; }
File stems() { return Folders::cache ("stems"); }
/** The stand-in for Python, and how often it has run. */
struct Fake
{
    File log = tempDir().getChildFile ("runs.txt"); Fake() { log.deleteFile(); stems().deleteRecursively(); how (""); _putenv_s ("YOSEGI_PYTHON", YOSEGI_FAKE_PYTHON); _putenv_s ("YOSEGI_FAKE_LOG", log.getFullPathName().toRawUTF8()); } ~Fake() { how (""); _putenv_s ("YOSEGI_PYTHON", ""); _putenv_s ("YOSEGI_FAKE_LOG", ""); }
    void how (const char* h) { _putenv_s ("YOSEGI_FAKE", h); } int runs() const { auto l = juce::StringArray::fromLines (log.loadFileAsString()); l.removeEmptyStrings(); return l.size(); }
    juce::StringArray folders() const { juce::StringArray r; for (auto& f : stems().findChildFiles (File::findDirectories, false)) r.add (f.getFileName()); return r; }
};
Separation split (const Source& s, const char* model = "htdemucs", int passes = 1, const Job& j = {}) { return separate (s, 48000, model, Device::automatic, passes, j); }
Source song (int seed, int channels = 2, int64 frames = 30000) { return makeSource (frames, channels, noise (0.4, seed)); }
}

TEST ("stems: they are kept with a list of what they are")
{
    Fake py; const auto s = song (1); auto r = split (s); CHECK (! r.cached && r.device == "cpu" && r.stems.size() == 4 && py.runs() == 1); r = split (s); CHECK (r.cached && py.runs() == 1); const auto f = PcmFile::open (s), v = PcmFile::open (r.stems[0].source); CHECK (r.stems[0].name == "vocals"); CHECK_NEAR (v->data()[777], f->data()[777] * 0.4f, 1e-6);
    const auto dir = File (r.stems[0].source.path).getParentDirectory(); const auto list = readJson (dir.getChildFile ("stems.json"), 1 << 20); CHECK (list["model"] == "htdemucs" && (int) list["rate"] == 48000 && (juce::int64) list["frames"] == s.frames && (int) list["channels"] == 2 && list["weights"] == "fake" && list["source"].toString() == contentHash (File (s.path), {}) && list["script"].toString().length() == 32 && list["stems"]["drums"].toString().length() == 32); CHECK (dir.getNumberOfChildFiles (File::findFiles) == 5 && py.folders().size() == 1);
    // Anything that would sound different is another separation.
    CHECK (! split (s, "htdemucs_ft").cached && ! split (s, "htdemucs", 2).cached); { const auto other = song (2); CHECK (! split (other).cached); File (s.path).copyFileTo (File (other.path)); const auto again = split (other); CHECK (again.cached); } CHECK (py.runs() == 4); auto mono = s; mono.channels = 1; mono.frames *= 2; CHECK (! split (mono).cached && py.runs() == 5);
    CHECK (whyNot ([&] { split (s, "..\\..\\evil"); }).contains ("Unknown")); CHECK (whyNot ([&] { split ({ "C:\\nowhere.f32", 100, 2 }); }).contains ("missing")); CHECK (py.runs() == 5);
}
TEST ("stems: damaged ones are made again")
{
    Fake py; const auto s = song (3); const auto first = split (s); const auto dir = File (first.stems[0].source.path).getParentDirectory(); int runs = 1; auto again = [&] (const char* what) { const auto r = split (s); that (! r.cached && py.runs() == ++runs, "made again", what, __LINE__); that (split (s).cached && py.runs() == runs, "and kept", what, __LINE__); }; const auto bass = dir.getChildFile ("bass.f32");
    { juce::FileOutputStream o (bass); o.setPosition (5000); o.writeInt (12345); } again ("one number is another"); { juce::FileOutputStream o (bass); o.setPosition (100); o.truncate(); } again ("cut off"); bass.deleteFile(); again ("one is missing"); dir.getChildFile ("stems.json").deleteFile(); again ("no list"); dir.getChildFile ("stems.json").replaceWithText ("{\"version\":1"); again ("half a list"); dir.getChildFile ("stems.json").replaceWithText (dir.getChildFile ("stems.json").loadFileAsString().replace ("48000", "44100")); again ("a list of something else");
}
TEST ("stems: a run that fails leaves nothing behind")
{
    Fake py; const auto s = song (4); py.how ("crash"); CHECK (whyNot ([&] { split (s); }) == "The model went wrong"); CHECK (py.folders().isEmpty()); py.how ("short"); CHECK (whyNot ([&] { split (s); }).contains ("incomplete")); CHECK (py.folders().isEmpty()); py.how ("slow"); const auto t = juce::Time::getMillisecondCounter(); CHECK (whyNot ([&] { Job j; j.cancelled = [t] { return juce::Time::getMillisecondCounter() - t > 500; }; split (s, "htdemucs", 1, j); }) == "cancelled"); that (juce::Time::getMillisecondCounter() - t < 3000, "stops soon", {}, __LINE__); CHECK (py.folders().isEmpty()); py.how ("");
    // One that Yosegi did not survive is cleared away by the next.
    stems().getChildFile (".new-dead/drums.f32").create(); stems().getChildFile (".old-dead").createDirectory(); CHECK (! split (s).cached); const auto left = py.folders(); that (left.size() == 1 && ! left[0].startsWithChar ('.'), "left over", left.joinIntoString (", "), __LINE__);
    _putenv_s ("YOSEGI_PYTHON", "python.exe"); CHECK (separationPython() == File()); CHECK (separationSupport().problem.contains ("YOSEGI_PYTHON")); _putenv_s ("YOSEGI_PYTHON", "C:\\gone\\python.exe"); CHECK (separationSupport().problem.contains ("C:\\gone"));
}
TEST ("stems: the same song twice at once is separated once")
{
    Fake py; const auto s = song (5), o = song (6); std::vector<std::thread> all; std::atomic<int> good { 0 }; for (int i = 0; i < 6; ++i) all.emplace_back ([&, i] { try { good += split (i % 2 ? s : o).stems.size() == 4; } catch (const std::exception&) {} }); for (auto& t : all) t.join(); CHECK (good == 6 && py.runs() == 2 && py.folders().size() == 2);
}
TEST ("stems: a project gets what belongs to its recording")
{
    Fake py; auto mediaOf = [] (int seed) { const auto wav = tempDir().getChildFile ("song" + String (seed) + ".wav"); runTool ({ toolPath ("ffmpeg"), "-v", "error", "-y", "-f", "f32le", "-ar", "48000", "-ac", "2", "-i", song (seed).path, "-c:a", "pcm_f32le", wav.getFullPathName() }, {}); return importMedia (wav, 48000, {}); }; const auto a = mediaOf (11), b = mediaOf (12);
    // Whatever the project says about the sound of a recording, its content decides.
    { auto m = a; m.source = b.source; const auto d = decoded (m, 48000); CHECK (d && *d == a.source); CHECK (! decoded (a, 44100)); m.hash = "..\\..\\x"; CHECK (! decoded (m, 48000)); m.hash = {}; CHECK (! decoded (m, 48000)); }
    Media drums; drums.kind = Media::Kind::stem; drums.stem = "drums"; drums.model = "htdemucs"; for (auto& t : split (a.source).stems) if (t.name == "drums") drums.source = t.source; CHECK (stemFits (drums, a, 48000) && ! stemFits (drums, b, 48000) && ! stemFits (drums, a, 44100)); { auto m = drums; m.model = "htdemucs_ft"; CHECK (! stemFits (m, a, 48000)); m = drums; m.stem = "bass"; CHECK (! stemFits (m, a, 48000)); m = drums; m.source = a.source; CHECK (! stemFits (m, a, 48000)); m = drums; m.source.frames--; CHECK (! stemFits (m, a, 48000)); }
    // Those from before there was a list are named after the recording.
    { const auto old = stems().getChildFile (cacheKey (a.source.path) + "_htdemucs_1/drums.f32"); old.getParentDirectory().createDirectory(); File (drums.source.path).copyFileTo (old); auto m = drums; m.source.path = old.getFullPathName(); CHECK (stemFits (m, a, 48000) && ! stemFits (m, b, 48000)); }
    // Edited clips: another recording, another edit, and a file that is not what it should be.
    Recipe r; r.reversed = true; r.speed = 1.25; r.edits = { { "e", 1000, 9000, 200, 2000, -30, 1024, {}, false } }; const auto x = renderRecipe (a.source, 48000, r, {}); CHECK (renderRecipe (a.source, 48000, r, {}) == x && ! (renderRecipe (b.source, 48000, r, {}).first == x.first)); { auto q = r; q.edits[0].gainDb = -20; const auto y = renderRecipe (a.source, 48000, q, {}); CHECK (! (y.first == x.first) && y.second == x.second); }
    const auto was = contentHash (File (x.first.path), {}); { juce::FileOutputStream o (File (x.first.path)); o.setPosition (400); o.truncate(); } CHECK (renderRecipe (a.source, 48000, r, {}) == x && contentHash (File (x.first.path), {}) == was);
}
TEST ("stems: the cache keeps to its size")
{
    Fake py; const auto clips = Folders::cache ("clips"); clips.deleteRecursively(); clips.createDirectory(); const auto now = juce::Time::getCurrentTime(); auto put = [&] (const char* n, int kb, double days) { const auto f = clips.getChildFile (n); juce::MemoryBlock b ((size_t) kb * 1024, true); f.replaceWithData (b.getData(), b.getSize()); f.setLastModificationTime (now - juce::RelativeTime::days (days)); return f; };
    const auto oldest = put ("a.f32", 100, 9), old = put ("b.f32", 100, 5), older = put ("c.f32", 100, 7), fresh = put ("d.f32", 100, 0.1); const auto s = split (song (7)); const auto dir = File (s.stems[0].source.path).getParentDirectory(); dir.getChildFile ("stems.json").setLastModificationTime (now - juce::RelativeTime::days (6)); const auto pcm = Folders::cache ("pcm").getChildFile ("keep.f32"); pcm.create();
    trimCache (int64 (1) << 40); CHECK (oldest.exists() && dir.exists()); trimCache (350 * 1024); that (! oldest.exists() && ! older.exists() && ! dir.exists() && old.exists(), "the oldest go first", String (oldest.exists() ? "a" : "") + (older.exists() ? "c" : "") + (dir.exists() ? "stems" : "") + (old.exists() ? "b" : ""), __LINE__); trimCache (0); CHECK (! old.exists() && fresh.exists() && pcm.exists() && py.folders().isEmpty());
}
TEST ("stems: a long edit takes no more memory than a short one")
{
    // Twenty minutes in a mapped file, as clips are edited. The whole of it used to be copied, and once more in double precision.
    const int64 frames = 48000LL * 60 * 20; const auto f = tempDir().getChildFile ("long.f32"); { juce::FileOutputStream o (f); std::vector<float> x (48000 * 2); for (size_t i = 0; i < x.size(); ++i) x[i] = 0.3f * (float) std::sin ((double) (i / 2) * 2 * pi * 1000 / 48000); for (int k = 0; k < 60 * 20; ++k) o.write (x.data(), x.size() * 4); }
    auto taken = [] { PROCESS_MEMORY_COUNTERS_EX c {}; c.cb = sizeof (c); GetProcessMemoryInfo (GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*> (&c), sizeof (c)); return (int64) c.PrivateUsage; }; const auto before = taken(); std::atomic<bool> done { false }; std::atomic<int64> most { 0 }; std::thread watch ([&] { while (! done) { most = std::max (most.load(), taken() - before); juce::Thread::sleep (2); } });
    SpectralEdit e; e.start = 0; e.end = frames; e.low = 500; e.high = 2000; e.gainDb = -120; e.fftSize = 2048; const auto t = juce::Time::getMillisecondCounter(); { juce::MemoryMappedFile m (f, juce::MemoryMappedFile::readWrite); auto* x = static_cast<float*> (m.getData()); applyEdit (x, 2, frames, 48000, e); double left = 0; for (int64 i = frames / 2; i < frames / 2 + 48000; ++i) left = std::max (left, (double) std::abs (x[i * 2])); that (left < 1e-4, "the tone is gone", String (left), __LINE__); } done = true; watch.join(); const auto ms = juce::Time::getMillisecondCounter() - t; that (most < 32 << 20 || watchedBuild, "memory", String (most / 1048576) + " MB", __LINE__); printf ("     20 minutes edited in %.1f s with %d MB\n", ms / 1000.0, (int) (most / 1048576));
    // Somebody who stops does not wait for the rest.
    { juce::MemoryMappedFile m (f, juce::MemoryMappedFile::readWrite); e.heal = true; const auto s = juce::Time::getMillisecondCounter(); applyEdit (static_cast<float*> (m.getData()), 2, frames, 48000, e, [s] { return juce::Time::getMillisecondCounter() - s > 200; }); that (juce::Time::getMillisecondCounter() - s < 400 || watchedBuild, "stops at once", String (juce::Time::getMillisecondCounter() - s) + " ms", __LINE__); } f.deleteFile();
}
TEST ("stems: temporary files belong to one run of the program")
{
    const auto mine = Folders::temporary(), all = mine.getParentDirectory(); CHECK (mine.isDirectory() && mine == Folders::temporary() && all == Folders::cache ("bounces")); File kept; { Temps t; kept = t (".f32"); kept.create(); CHECK (kept.getParentDirectory() == mine); } CHECK (! kept.exists());
    // What another run left, what one from before there were folders left, and what a run that is still going has.
    const auto dead = all.getChildFile ("run-dead/x.f32"), loose = all.getChildFile ("loose.f32"), own = mine.getChildFile ("own.f32"), notes = all.getChildFile ("run-other/live.f32"); for (auto& f : { dead, loose, own, notes }) f.create(); loose.setLastModificationTime (juce::Time::getCurrentTime() - juce::RelativeTime::days (2)); const auto young = all.getChildFile ("young.f32"); young.create();
    std::atomic<bool> held { false }, go { false }; std::thread other ([&] { juce::InterProcessLock l (Folders::runLock ("run-other")); l.enter (0); held = true; while (! go) juce::Thread::sleep (5); }); while (! held) juce::Thread::sleep (5); clearTemporary(); CHECK (! dead.getParentDirectory().exists() && ! loose.exists() && young.exists() && own.exists() && notes.exists()); go = true; other.join(); clearTemporary(); CHECK (! notes.getParentDirectory().exists() && own.exists()); young.deleteFile(); own.deleteFile();
}
