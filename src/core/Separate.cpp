#include "Separate.h"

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

static juce::File python()
{
    const auto env = juce::SystemStats::getEnvironmentVariable ("YOSEGI_PYTHON", {}); if (env.isNotEmpty()) return juce::File (env);
    return juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile (".yosegi/python/Scripts/python.exe"); // shared by test runs, which have a home of their own
}
juce::File helperFile (const String& name)
{
    // Beside the program when installed, or in the source folder during development.
    const auto beside = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getSiblingFile ("helper").getChildFile (name); return beside.existsAsFile() ? beside : juce::File (YOSEGI_SOURCE_DIR).getChildFile ("helper").getChildFile (name);
}
static juce::File script() { return helperFile ("separate.py"); }

SeparationSupport separationSupport()
{
    SeparationSupport s; if (! python().existsAsFile() || ! script().existsAsFile()) { s.problem = "Separation is not set up yet. Choose Set it up to install it."; return s; }
    try { const auto t = runTool ({ python().getFullPathName(), "-I", "-c", "import torch, soxr, demucs.pretrained; print('gpu=' + (torch.cuda.get_device_name(0) if torch.cuda.is_available() else ''))" }, {}); s.ready = true; s.gpu = t.fromLastOccurrenceOf ("gpu=", false, false).trim(); }
    catch (const std::exception& e) { s.problem = String ("Separation cannot start: ") + e.what(); } return s;
}

Separation separate (const Source& src, int rate, const String& model, Device device, int passes, const Job& job)
{
    const auto& models = separationModels(); const auto it = std::find_if (models.begin(), models.end(), [&] (auto& m) { return model == m.key; }); if (it == models.end()) throw std::runtime_error ("Unknown separation model");
    const auto dir = Folders::cache ("stems").getChildFile (cacheKey (src.path) + "_" + model + "_" + String (passes)); Separation r;
    auto load = [&] { r.stems.clear(); for (auto* n : it->stems) { const auto f = dir.getChildFile (String (n) + ".f32"); const Source s { f.getFullPathName(), f.getSize() / 8, 2 }; if (s.frames != src.frames) return false; r.stems.push_back ({ n, s }); } return true; };
    if (load()) { r.cached = true; return r; }
    dir.createDirectory(); job.update (0.01, "Starting Demucs"); const char* names[] { "auto", "cuda", "cpu" };
    try
    {
        runTool ({ python().getFullPathName(), "-I", "-u", script().getFullPathName(), src.path, String (src.channels), String (rate), model, names[(int) device], String (passes), dir.getFullPathName() }, job, [&] (const String& l)
        { if (! l.startsWithChar ('@')) return; const auto v = juce::JSON::parse (l.substring (1)); if (v["device"].isString()) r.device = v["device"].toString(); job.update ((double) v["progress"], v["message"].toString()); });
    }
    catch (...) { dir.deleteRecursively(); throw; }
    if (! load()) { dir.deleteRecursively(); throw std::runtime_error ("Demucs finished but its output is incomplete"); } return r;
}
} // namespace yosegi
