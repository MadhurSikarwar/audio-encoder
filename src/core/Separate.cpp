#include "Separate.h"
#include "System.h"
#include <set>

namespace yosegi
{
const std::vector<SeparationModel>& separationModels()
{
    static const std::vector<SeparationModel> m {
        { "htdemucs", "Demucs 4", "Fast, good quality", { "vocals", "drums", "bass", "other" } },
        { "htdemucs_ft", "Demucs 4 fine-tuned", "Best quality, four times slower", { "vocals", "drums", "bass", "other" } },
        { "htdemucs_6s", "Demucs 4 six-stem", "Adds guitar and piano. Piano is the weakest stem.", { "vocals", "drums", "bass", "guitar", "piano", "other" } } };
    return m;
}

juce::File separationPython()
{
    // The same order as in helper/setup.ps1, which installs it.
    const auto env = juce::SystemStats::getEnvironmentVariable ("YOSEGI_PYTHON", {}).unquoted().trim(); if (env.isNotEmpty()) return juce::File::isAbsolutePath (env) ? juce::File (env) : juce::File();
    const auto own = Folders::home().getChildFile ("python/Scripts/python.exe"); return own.existsAsFile() ? own : juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile (".yosegi/python/Scripts/python.exe"); // shared with test runs, which have a home of their own
}
static juce::File python() { return separationPython(); }
juce::File helperFile (const String& name)
{
    // Beside the program when installed, or in the source folder during development.
    const auto beside = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getSiblingFile ("helper").getChildFile (name); return beside.existsAsFile() ? beside : juce::File (YOSEGI_SOURCE_DIR).getChildFile ("helper").getChildFile (name);
}
static juce::File script() { return helperFile ("separate.py"); }

SeparationSupport separationSupport()
{
    SeparationSupport s; if (const auto env = juce::SystemStats::getEnvironmentVariable ("YOSEGI_PYTHON", {}); env.trim().isNotEmpty() && ! python().existsAsFile()) { s.problem = "YOSEGI_PYTHON names a program that is not there: " + env.trim().substring (0, 200); return s; } if (! python().existsAsFile() || ! script().existsAsFile()) { s.problem = "Separation is not set up yet. Choose Set it up to install it."; return s; }
    try { const auto t = runTool ({ python().getFullPathName(), "-I", "-c", "import torch, soxr, demucs.pretrained; print('gpu=' + (torch.cuda.get_device_name(0) if torch.cuda.is_available() else ''))" }, {}); s.ready = true; s.gpu = t.fromLastOccurrenceOf ("gpu=", false, false).trim(); }
    catch (const std::exception& e) { s.problem = String ("Separation cannot start: ") + e.what(); } return s;
}

/* ---------- the cache ----------
   Each result has a folder named after everything that decides how it sounds. A list in it says what belongs there. The folder gets its name in one step once all of it is there, so what has a name is whole. */
static juce::File stemsFolder() { return Folders::cache ("stems"); }
static constexpr const char* listName = "stems.json"; static constexpr int listVersion = 1;

/** What the list says, if the folder holds exactly that. The sound itself is only read with `closely`. */
static std::optional<std::vector<Stem>> readStems (const juce::File& dir, const var& want, const std::vector<const char*>& names, bool closely, const Job& job)
{
    const auto file = dir.getChildFile (listName); if (! file.existsAsFile()) return {}; var v; try { v = readJson (file, 1 << 20); } catch (const std::exception&) { return {}; }
    if ((int) v["version"] != listVersion) return {}; if (auto* o = want.getDynamicObject()) for (auto& p : o->getProperties()) if (p.name.toString() != "from" /* the same sound may have come from two files */ && v[p.name].toString() != p.value.toString()) return {};
    std::vector<Stem> r; const auto frames = (int64) want["frames"]; for (auto* n : names)
    {
        const Source s { dir.getChildFile (String (n) + ".f32").getFullPathName(), frames, 2 }; if (juce::File (s.path).getSize() != frames * 8 || v["stems"][n].toString().isEmpty()) return {};
        if (closely && contentHash (juce::File (s.path), job) != v["stems"][n].toString()) return {}; r.push_back ({ n, s });
    } return r;
}
/** Moves a folder out of the way before deleting it, so that nobody finds half of it. Leaves one alone that is in use. */
static bool dropFolder (const juce::File& d) { const auto away = d.getSiblingFile (".old-" + newId()); return moveToNew (d, away) && away.deleteRecursively(); }

bool stemFits (const Media& stem, const Media& parent, int rate)
{
    const juce::File f (stem.source.path); const auto dir = f.getParentDirectory(); if (! ownCache (stem.source) || ! present (stem.source) || dir.getParentDirectory() != stemsFolder() || f.getFileNameWithoutExtension() != stem.stem || stem.source.frames != parent.source.frames || f.getSize() != stem.source.frames * 8) return false;
    if (const auto list = dir.getChildFile (listName); list.existsAsFile()) try { const auto v = readJson (list, 1 << 20); const bool fits = v["model"].toString() == stem.model && (int) v["rate"] == rate && v["from"].toString() == juce::File (parent.source.path).getFileName(); if (fits) list.setLastModificationTime (juce::Time::getCurrentTime()); return fits; } catch (const std::exception&) { return false; }
    return dir.getFileName().startsWith (cacheKey (parent.source.path) + "_" + stem.model + "_"); // made before there was a list
}

void trimCache (int64 mostBytes)
{
    // Stems and edited clips can be made again. What was decoded from recordings stays, because a recording may lie on a disk that is not connected.
    struct Entry { juce::File f; int64 bytes; juce::Time used; }; std::vector<Entry> all; int64 sum = 0; const auto now = juce::Time::getCurrentTime();
    for (auto& d : stemsFolder().findChildFiles (juce::File::findDirectories, false)) { if (d.getFileName().startsWithChar ('.')) continue; int64 n = 0; for (auto& f : d.findChildFiles (juce::File::findFiles, false)) n += f.getSize(); const auto list = d.getChildFile (listName); all.push_back ({ d, n, (list.existsAsFile() ? list : d).getLastModificationTime() }); }
    for (auto& f : Folders::cache ("clips").findChildFiles (juce::File::findFiles, false, "*.f32")) all.push_back ({ f, f.getSize(), f.getLastModificationTime() });
    for (auto& e : all) sum += e.bytes; std::sort (all.begin(), all.end(), [] (auto& a, auto& b) { return a.used < b.used; });
    for (auto& e : all) { if (sum <= mostBytes) return; if (now - e.used < juce::RelativeTime::hours (12)) continue; if (e.f.isDirectory() ? dropFolder (e.f) : e.f.deleteFile()) sum -= e.bytes; }
}

Separation separate (const Source& src, int rate, const String& model, Device device, int passes, const Job& job)
{
    const auto& models = separationModels(); const auto it = std::find_if (models.begin(), models.end(), [&] (auto& m) { return model == m.key; }); if (it == models.end()) throw std::runtime_error ("Unknown separation model"); if (! present (src)) throw std::runtime_error ("The recording to separate is missing"); passes = juce::jlimit (1, 20, passes);
    // The script is part of the name. When it changes, what it made before is not what it would make now.
    auto* w = new juce::DynamicObject(); const var want (w); job.update (0, "Checking"); w->setProperty ("source", contentHash (juce::File (src.path), job)); w->setProperty ("from", juce::File (src.path).getFileName()); w->setProperty ("rate", rate); w->setProperty ("channels", src.channels); w->setProperty ("frames", src.frames); w->setProperty ("model", model); w->setProperty ("passes", passes); w->setProperty ("script", contentHash (script(), job));
    String key ("stems"); for (auto& p : w->getProperties()) if (p.name.toString() != "from") key << "|" << p.value.toString(); const auto dir = stemsFolder().getChildFile (cacheKey (key));
    static juce::CriticalSection seenLock; static std::map<String, String> seen; auto state = [&] { String t; for (auto* n : it->stems) t << dir.getChildFile (String (n) + ".f32").getLastModificationTime().toMilliseconds() << "|"; return t; }; auto known = [&] { const juce::ScopedLock l (seenLock); const auto i = seen.find (dir.getFullPathName()); return i != seen.end() && i->second == state(); }; auto remember = [&] { const juce::ScopedLock l (seenLock); seen[dir.getFullPathName()] = state(); };
    // What has been read through once in this run, and has not been written to since, is only looked at the next time.
    Separation r; auto load = [&] { auto v = readStems (dir, want, it->stems, ! known(), job); if (! v) return false; remember(); dir.getChildFile (listName).setLastModificationTime (juce::Time::getCurrentTime()); r.stems = std::move (*v); return true; };
    if (load()) { r.cached = true; return r; }
    // One at a time on the whole computer. Two would not fit on a graphics card, and whoever waited for the same song finds it done.
    juce::InterProcessLock lock ("yosegi-separation"); for (int n = 0; ! lock.enter (n ? 100 : 0); ++n) job.update (0, "Waiting for another separation"); if (load()) { r.cached = true; return r; }
    for (auto& d : stemsFolder().findChildFiles (juce::File::findDirectories, false, ".*")) d.deleteRecursively(); // nobody else can be working in here now, so these were left behind
    const auto stage = stemsFolder().getChildFile (".new-" + newId()); struct Clean { juce::File f; ~Clean() { if (f.exists()) f.deleteRecursively(); } } clean { stage }; if (stage.createDirectory().failed()) throw std::runtime_error (("Could not write to " + stage.getParentDirectory().getFullPathName()).toStdString()); job.update (0.01, "Starting Demucs"); const char* names[] { "auto", "cuda", "cpu" }; auto* list = new juce::DynamicObject(); const var made (list);
    runTool ({ python().getFullPathName(), "-I", "-u", script().getFullPathName(), src.path, String (src.channels), String (rate), model, names[juce::jlimit (0, 2, (int) device)], String (passes), stage.getFullPathName() }, job.part (0, 0.96), [&] (const String& l)
    { if (! l.startsWithChar ('@')) return; const auto v = juce::JSON::parse (l.substring (1)); if (v["device"].isString()) r.device = v["device"].toString(); if (v["weights"].isString()) list->setProperty ("weights", v["weights"]); job.update (v["progress"].isVoid() ? 0.05 : 0.96 * (double) v["progress"], v["message"].toString()); });
    for (auto& p : w->getProperties()) list->setProperty (p.name, p.value); list->setProperty ("version", listVersion); list->setProperty ("device", r.device); auto* stems = new juce::DynamicObject(); list->setProperty ("stems", stems);
    for (auto* n : it->stems) { const auto f = stage.getChildFile (String (n) + ".f32"); if (f.getSize() != src.frames * 8) throw std::runtime_error ("Demucs finished but its output is incomplete"); job.update (0.97, "Checking"); stems->setProperty (n, contentHash (f, job)); }
    for (auto& f : stage.findChildFiles (juce::File::findFiles, false)) if (! f.hasFileExtension ("f32")) f.deleteFile(); if (const auto k = writeSafely (stage.getChildFile (listName), juce::JSON::toString (made)); ! k) throw std::runtime_error (("Could not write the stems. " + k.problem).toStdString());
    if (dir.exists() && ! dropFolder (dir)) throw std::runtime_error ("The stems from before are damaged and in use. Close the project that plays them, then try again"); if (! moveToNew (stage, dir)) throw std::runtime_error (("Could not write the stems. " + fileProblem (lastFileError())).toStdString()); remember();
    const auto device_ = r.device; if (! load()) throw std::runtime_error ("Demucs finished but its output is incomplete"); r.device = device_; return r;
}
} // namespace yosegi
