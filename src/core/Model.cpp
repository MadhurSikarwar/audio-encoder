#include "Tempo.h"

namespace yosegi
{
String newId() { return juce::Uuid().toString().substring (0, 16); }
bool safeName (const String& s)
{
    static const juce::StringArray devices { "con", "prn", "aux", "nul" }; const auto low = s.toLowerCase(); if (devices.contains (low) || (low.length() == 4 && (low.startsWith ("com") || low.startsWith ("lpt")))) return false; // Windows keeps these for itself
    return s.isNotEmpty() && s.length() <= 64 && s.containsOnly ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_");
}

Project::Project() { Track m; m.id = "master"; m.name = "Master"; m.kind = Track::Kind::master; master = std::make_shared<Track> (std::move (m)); }

int Project::indexOf (const String& trackId) const { for (size_t i = 0; i < tracks.size(); ++i) if (tracks[i]->id == trackId) return (int) i; return -1; }

const Track* Project::track (const String& trackId) const
{
    if (trackId == "master") return master.get();
    const int i = indexOf (trackId); return i < 0 ? nullptr : tracks[(size_t) i].get();
}

Track* Project::edit (const String& trackId)
{
    const int i = indexOf (trackId); if (i < 0 && trackId != "master") return nullptr;
    auto& slot = i < 0 ? master : tracks[(size_t) i];
    // A track that belongs to this project alone has not been published yet. Every track is made as a changeable one.
    if (slot.use_count() == 1) { std::atomic_thread_fence (std::memory_order_acquire); return const_cast<Track*> (slot.get()); }
    auto copy = std::make_shared<Track> (*slot); auto* p = copy.get(); slot = std::move (copy); return p;
}

Track& Project::add (Track t, int index)
{
    auto p = std::make_shared<Track> (std::move (t)); auto& ref = *p;
    tracks.insert (index < 0 || index > (int) tracks.size() ? tracks.end() : tracks.begin() + index, std::move (p)); return ref;
}

int64 Project::end() const { int64 e = 0; for (auto& t : tracks) for (auto& c : t->clips) e = std::max (e, c.end()); return e; }

std::pair<const Track*, const Clip*> Project::clip (const String& clipId) const
{
    for (auto& t : tracks) for (auto& c : t->clips) if (c.id == clipId) return { t.get(), &c };
    return {};
}
std::pair<Track*, Clip*> Project::editClip (const String& clipId)
{
    if (auto [t, c] = clip (clipId); c) { auto* e = edit (t->id); for (auto& x : e->clips) if (x.id == clipId) return { e, &x }; }
    return {};
}

const std::vector<Effect>* Project::effectsOf (const String& id) const { if (const auto* t = track (id)) return &t->effects; const auto* c = clip (id).second; return c ? &c->effects : nullptr; }
std::vector<Effect>* Project::editEffects (const String& id) { if (auto* t = edit (id)) return &t->effects; auto* c = editClip (id).second; return c ? &c->effects : nullptr; }

bool Project::wouldLoop (const String& from, const String& to) const
{
    // Each bus is looked at once. Following every way through many buses that feed each other would never end.
    std::set<String> seen; std::vector<String> next { to };
    while (! next.empty())
    {
        const auto id = next.back(); next.pop_back(); if (id == from) return true; if (! seen.insert (id).second) continue; auto* t = track (id); if (t == nullptr || t->kind == Track::Kind::master) continue;
        if (t->output.isNotEmpty()) next.push_back (t->output); for (auto& s : t->sends) next.push_back (s.bus);
    }
    return false;
}

/* ---------- effects ---------- */
const std::vector<FxSpec>& allSpecs()
{
    using P = Param;
    static const std::vector<const char*> onOff { "Off", "On" };
    static const std::vector<FxSpec> all {
        { FxType::synth, "synth", "Yosegi synth", "Eight instruments made from scratch", {
            { "sound", "Sound", 0, 7, 0, "", 1, false, { "Electric piano", "Organ", "Soft pad", "Plucked string", "Bass", "Lead", "Bells", "Drum kit" } }, { "bright", "Brightness", 0, 100, 50, "%", 1 }, { "attack", "Attack", 0, 3000, 0, "ms", 1 }, { "release", "Release", 10, 6000, 300, "ms", 1, true },
            { "vibrato", "Vibrato", 0, 100, 0, "%", 1 }, { "touch", "Touch", 0, 100, 70, "%", 1 }, { "tune", "Tune", -1200, 1200, 0, "cents", 1 }, { "level", "Level", -36, 12, 0, "dB" } } },
        { FxType::sampler, "sampler", "Sampler", "Plays any recording from the keyboard", {
            { "root", "Recorded note", 0, 127, 60, "", 1 }, { "mode", "Plays", 0, 2, 0, "", 1, false, { "While held", "To the end", "Looped" } }, { "start", "Start", 0, 100, 0, "%", 0.1 }, { "attack", "Attack", 0, 2000, 1, "ms", 1 }, { "release", "Release", 1, 5000, 120, "ms", 1, true },
            { "touch", "Touch", 0, 100, 70, "%", 1 }, { "tune", "Tune", -1200, 1200, 0, "cents", 1 }, { "level", "Level", -36, 12, 0, "dB" } } },
        { FxType::eq, "eq", "Parametric EQ", "Shape tone with draggable bands", { { "output", "Output", -24, 24, 0, "dB" } } },
        { FxType::compressor, "compressor", "Compressor", "Evens out level", {
            { "threshold", "Threshold", -60, 0, -20, "dB", 0.5 }, { "ratio", "Ratio", 1, 20, 3, ":1", 0.1, true }, { "knee", "Knee", 0, 24, 6, "dB", 0.5 },
            { "attack", "Attack", 0.1, 200, 15, "ms", 0.1, true }, { "release", "Release", 10, 2000, 140, "ms", 1, true }, { "makeup", "Makeup", -12, 24, 0, "dB" },
            { "mix", "Mix", 0, 100, 100, "%", 1 }, { "lowcut", "Detector low cut", 20, 500, 20, "Hz", 1, true }, { "detect", "Detect", 0, 1, 0, "", 1, false, { "Peak", "RMS" } } } },
        { FxType::multiband, "multiband", "Multiband compressor", "Three bands with phase-matched crossovers", {
            { "low", "Low split", 40, 500, 160, "Hz", 1, true }, { "high", "High split", 800, 12000, 3500, "Hz", 10, true },
            { "tl", "Low threshold", -60, 0, -22, "dB", 0.5 }, { "tm", "Mid threshold", -60, 0, -22, "dB", 0.5 }, { "th", "High threshold", -60, 0, -26, "dB", 0.5 },
            { "ratio", "Ratio", 1, 10, 2, ":1", 0.1, true }, { "attack", "Attack", 0.5, 200, 20, "ms", 0.1, true }, { "release", "Release", 20, 1500, 160, "ms", 1, true },
            { "gl", "Low gain", -12, 12, 0, "dB" }, { "gm", "Mid gain", -12, 12, 0, "dB" }, { "gh", "High gain", -12, 12, 0, "dB" } } },
        { FxType::limiter, "limiter", "Limiter", "True-peak detection with look-ahead", {
            { "gain", "Drive", 0, 24, 0, "dB" }, { "ceiling", "Ceiling", -12, 0, -1, "dBTP" }, { "release", "Release", 5, 1000, 80, "ms", 1, true } } },
        { FxType::gate, "gate", "Noise gate", "Silences what falls below a level", {
            { "threshold", "Threshold", -90, 0, -48, "dB", 0.5 }, { "range", "Range", -90, 0, -40, "dB", 0.5 }, { "attack", "Attack", 0.05, 50, 0.3, "ms", 0.05, true },
            { "hold", "Hold", 0, 500, 60, "ms", 1 }, { "release", "Release", 5, 1500, 180, "ms", 1, true } } },
        { FxType::deesser, "deesser", "De-esser", "Tames harsh s and t sounds", {
            { "freq", "Frequency", 2000, 12000, 6000, "Hz", 10, true }, { "threshold", "Threshold", -60, 0, -30, "dB", 0.5 }, { "range", "Most reduction", 0, 24, 8, "dB", 0.5 },
            { "listen", "Listen to band", 0, 1, 0, "", 1, false, onOff } } },
        { FxType::transient, "transient", "Transient shaper", "Attack and sustain at any level", {
            { "attack", "Attack", -100, 100, 30, "%", 1 }, { "sustain", "Sustain", -100, 100, 0, "%", 1 }, { "output", "Output", -18, 18, 0, "dB" } } },
        { FxType::saturation, "saturation", "Saturation", "Adds harmonics, oversampled four times", {
            { "drive", "Drive", 0, 36, 6, "dB" }, { "colour", "Colour", 0, 2, 0, "", 1, false, { "Tape", "Tube", "Hard" } }, { "tone", "Tone", 1000, 20000, 20000, "Hz", 10, true },
            { "mix", "Mix", 0, 100, 100, "%", 1 }, { "output", "Output", -24, 12, 0, "dB" } } },
        { FxType::reverb, "reverb", "Reverb", "Rooms to halls", {
            { "mix", "Mix", 0, 100, 18, "%", 1 }, { "decay", "Decay", 0.1, 10, 1.4, "s", 0.05, true }, { "size", "Size", 0.3, 1.5, 0.8, "x", 0.01 }, { "predelay", "Pre-delay", 0, 200, 18, "ms", 1 },
            { "damping", "Damping", 1000, 20000, 6500, "Hz", 10, true }, { "lowcut", "Low cut", 20, 1000, 180, "Hz", 1, true }, { "width", "Width", 0, 100, 100, "%", 1 } } },
        { FxType::delay, "delay", "Delay", "Echo with filtered repeats", {
            { "time", "Time", 1, 2000, 350, "ms", 1, true }, { "feedback", "Feedback", 0, 95, 35, "%", 1 }, { "mix", "Mix", 0, 100, 25, "%", 1 }, { "lowcut", "Low cut", 20, 2000, 150, "Hz", 1, true },
            { "highcut", "High cut", 500, 20000, 7000, "Hz", 10, true }, { "mode", "Stereo", 0, 1, 0, "", 1, false, { "Straight", "Ping-pong" } }, { "sync", "Follow tempo", 0, 13, 0, "", 1, false, noteNames() } } },
        { FxType::chorus, "chorus", "Chorus", "Movement and thickness", {
            { "rate", "Rate", 0.05, 8, 0.7, "Hz", 0.01, true }, { "depth", "Depth", 0, 100, 40, "%", 1 }, { "delay", "Delay", 1, 30, 9, "ms", 0.1 }, { "feedback", "Feedback", 0, 90, 0, "%", 1 },
            { "mix", "Mix", 0, 100, 40, "%", 1 } } },
        { FxType::width, "width", "Stereo width", "Mid and side balance", { { "width", "Width", 0, 200, 100, "%", 1 }, { "monobelow", "Mono below", 0, 400, 0, "Hz", 1 } } },
        { FxType::bass, "bass", "Bass enhancer", "Low resonance with harmonics small speakers can play", {
            { "freq", "Centre", 40, 220, 85, "Hz", 1, true }, { "boost", "Boost", 0, 15, 4, "dB" }, { "harmonics", "Harmonics", 0, 100, 25, "%", 1 }, { "subcut", "Sub cut", 10, 60, 28, "Hz", 1, true } } },
        { FxType::clarity, "clarity", "Clarity", "Attack and presence above a split frequency", {
            { "freq", "Split", 800, 8000, 2200, "Hz", 10, true }, { "attack", "Attack", 0, 100, 40, "%", 1 }, { "presence", "Presence", -6, 12, 2.5, "dB" }, { "harmonics", "Edge", 0, 100, 10, "%", 1 } } },
        { FxType::hum, "hum", "Hum remover", "Narrow notches on the mains frequency", {
            { "freq", "Mains", 45, 65, 50, "Hz", 0.01 }, { "harmonics", "Harmonics", 1, 16, 6, "", 1 }, { "depth", "Depth", -60, 0, -36, "dB", 1 }, { "width", "Width", 0.5, 12, 2, "Hz", 0.1, true } } },
        { FxType::denoise, "denoise", "Noise reduction", "Removes steady noise from a learned profile", {
            { "reduction", "Reduction", 0, 40, 14, "dB", 0.5 }, { "sensitivity", "Sensitivity", -10, 20, 4, "dB", 0.5 }, { "transients", "Keep attacks", 0, 100, 80, "%", 1 } } },
        { FxType::declick, "declick", "Click remover", "Takes out clicks, crackle and mouth noise", {
            { "sensitivity", "Sensitivity", 0, 100, 50, "%", 1 }, { "longest", "Longest click", 0.1, 5, 1.5, "ms", 0.1, true }, { "listen", "Listen to clicks", 0, 1, 0, "", 1, false, onOff } } },
        { FxType::declip, "declip", "Clipping repair", "Rebuilds peaks that were cut off", {
            { "sensitivity", "Sensitivity", 0, 100, 40, "%", 1 }, { "output", "Output", -18, 0, -3, "dB" } } },
        { FxType::pitch, "pitch", "Pitch correction", "Moves one voice or instrument to the notes of a scale", {
            { "key", "Key", 0, 11, 0, "", 1, false, { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" } }, { "scale", "Scale", 0, 5, 0, "", 1, false, { "Every note", "Major", "Minor", "Harmonic minor", "Major pentatonic", "Minor pentatonic" } },
            { "speed", "Glide", 0, 400, 40, "ms", 1 }, { "amount", "Amount", 0, 100, 100, "%", 1 }, { "tune", "A is", 415, 466, 440, "Hz", 0.1 }, { "range", "Voice", 0, 2, 1, "", 1, false, { "Low", "Middle", "High" } } } },
        { FxType::room, "room", "Room", "Real spaces, computed from their size and materials", {
            { "room", "Space", 0, 8, 2, "", 1, false, { "Vocal booth", "Studio", "Chamber", "Wooden hall", "Concert hall", "Church", "Stairwell", "Steel plate", "My recording" } }, { "mix", "Mix", 0, 100, 20, "%", 1 }, { "decay", "Decay", 40, 200, 100, "%", 1 }, { "predelay", "Pre-delay", 0, 200, 0, "ms", 1 },
            { "lowcut", "Low cut", 20, 1000, 120, "Hz", 1, true }, { "highcut", "High cut", 1000, 20000, 12000, "Hz", 10, true }, { "width", "Width", 0, 150, 100, "%", 1 } } },
        { FxType::amp, "amp", "Guitar amp", "Tube amplifier, speaker and microphone", {
            { "model", "Amp", 0, 3, 1, "", 1, false, { "Clean", "Crunch", "Lead", "Bass" } }, { "gain", "Gain", 0, 10, 5, "", 0.1 }, { "bass", "Bass", 0, 10, 5, "", 0.1 }, { "mid", "Middle", 0, 10, 5, "", 0.1 }, { "treble", "Treble", 0, 10, 5, "", 0.1 }, { "presence", "Presence", 0, 10, 5, "", 0.1 },
            { "cab", "Speaker", 0, 4, 2, "", 1, false, { "None", "One 12 inch", "Two 12 inch", "Four 12 inch", "Bass, four 10 inch" } }, { "mic", "Microphone", 0, 100, 50, "%", 1 }, { "level", "Level", -24, 12, 0, "dB" } } },
        { FxType::gain, "gain", "Gain", "Trim, polarity and channel swap", {
            { "gain", "Gain", -48, 48, 0, "dB" }, { "invert", "Invert polarity", 0, 1, 0, "", 1, false, onOff }, { "swap", "Swap left and right", 0, 1, 0, "", 1, false, onOff }, { "mono", "Mono", 0, 1, 0, "", 1, false, onOff } } },
        { FxType::plugin, "plugin", "Plugin", "", {} },
    };
    return all;
}
const FxSpec& spec (FxType t) { return allSpecs()[(size_t) t]; }

static int paramIndex (FxType t, const char* key) { auto& p = spec (t).params; for (size_t i = 0; i < p.size(); ++i) if (std::strcmp (p[i].key, key) == 0) return (int) i; return -1; }
double Effect::get (const char* key) const { const int i = paramIndex (type, key); jassert (i >= 0); return i >= 0 && i < (int) params.size() ? params[(size_t) i] : 0; }
void Effect::set (const char* key, double v) { const int i = paramIndex (type, key); jassert (i >= 0); if (i >= 0 && i < (int) params.size()) params[(size_t) i] = v; }

const char* bandLabel (BandType t) { static const char* n[] { "Bell", "Low shelf", "High shelf", "High-pass", "Low-pass", "Band-pass", "Band-stop", "Notch" }; return n[(int) t]; }

const char* channelLabel (int c) { static const char* n[] { "Both", "Mid", "Side", "Left", "Right" }; return n[juce::jlimit (0, 4, c)]; }
Band makeBand (BandType type, double freq, double gain, double q)
{
    static std::atomic<int> next { 1 };
    Band b; b.id = next++; b.type = type; b.freq = freq; b.gain = gain;
    b.q = q > 0 ? q : type == BandType::notch ? 20 : type == BandType::bell || type == BandType::bandPass || type == BandType::bandStop ? 1 : 0.707;
    return b;
}

Effect makeEffect (FxType type, std::initializer_list<std::pair<const char*, double>> values, std::vector<Band> bands)
{
    Effect e; e.id = newId(); e.type = type;
    for (auto& p : spec (type).params) e.params.push_back (p.def);
    for (auto& [k, v] : values) e.set (k, v);
    if (type == FxType::eq)
    {
        e.bands = std::move (bands);
        if (e.bands.empty()) { e.bands = { makeBand (BandType::highPass, 30), makeBand (BandType::lowShelf, 110), makeBand (BandType::bell, 450), makeBand (BandType::bell, 3000), makeBand (BandType::highShelf, 9000) }; e.bands[0].on = false; }
    }
    return e;
}

std::vector<Effect> cloneEffects (std::vector<Effect> fx)
{
    for (auto& e : fx) { e.id = newId(); for (auto& b : e.bands) b.id = makeBand (b.type, b.freq).id; }
    return fx;
}

Track makeTrack (const String& name, int index, Track::Kind kind)
{
    static const juce::uint32 colours[] { 0xff3aa59b, 0xffecae2e, 0xffc4619a, 0xff5f90da, 0xff9fb03c, 0xffe97b2a, 0xffd9c39a, 0xffe0454a }; // eight woods, each with its own weave
    Track t; t.id = newId(); t.name = name; t.kind = kind; t.colour = colours[index & 7]; if (kind == Track::Kind::bus) t.height = 56; return t;
}

/* ---------- factory presets: starting points, since every source differs ---------- */
const std::vector<ChainPreset>& factoryPresets()
{
    using F = FxType; using B = BandType;
    static const std::vector<ChainPreset> all {
        { "Lead vocal", "Vocals", { makeEffect (F::eq, {}, { makeBand (B::highPass, 80), makeBand (B::bell, 280, -2.5, 1.1), makeBand (B::bell, 3500, 2, 0.9), makeBand (B::highShelf, 11000, 2) }), makeEffect (F::compressor, { { "threshold", -22 }, { "ratio", 3 }, { "attack", 8 }, { "release", 90 }, { "makeup", 3 } }), makeEffect (F::deesser), makeEffect (F::reverb, { { "mix", 12 }, { "decay", 1.6 }, { "predelay", 35 } }) } },
        { "Backing vocals", "Vocals", { makeEffect (F::eq, {}, { makeBand (B::highPass, 140), makeBand (B::bell, 400, -3, 1), makeBand (B::highShelf, 9000, 2.5) }), makeEffect (F::compressor, { { "threshold", -26 }, { "ratio", 4 }, { "attack", 4 }, { "release", 80 }, { "makeup", 4 } }), makeEffect (F::width, { { "width", 140 } }), makeEffect (F::reverb, { { "mix", 22 }, { "decay", 2 } }) } },
        { "Spoken voice", "Vocals", { makeEffect (F::gate, { { "threshold", -52 }, { "range", -18 }, { "hold", 180 }, { "release", 300 } }), makeEffect (F::eq, {}, { makeBand (B::highPass, 85), makeBand (B::bell, 220, -2, 1), makeBand (B::bell, 4000, 2.5, 0.8) }), makeEffect (F::deesser), makeEffect (F::compressor, { { "threshold", -24 }, { "ratio", 3.5 }, { "attack", 6 }, { "release", 120 }, { "makeup", 5 } }), makeEffect (F::limiter, { { "ceiling", -1.5 } }) } },
        { "Tuned vocal", "Vocals", { makeEffect (F::pitch, { { "speed", 60 } }), makeEffect (F::eq, {}, { makeBand (B::highPass, 80), makeBand (B::bell, 280, -2.5, 1.1), makeBand (B::highShelf, 11000, 2) }), makeEffect (F::compressor, { { "threshold", -22 }, { "ratio", 3 }, { "attack", 8 }, { "release", 90 }, { "makeup", 3 } }), makeEffect (F::deesser) } },
        { "Tabla clarity", "Tabla", { makeEffect (F::eq, {}, { makeBand (B::highPass, 38), makeBand (B::bell, 320, -3, 1.1), makeBand (B::bell, 3200, 2, 0.9), makeBand (B::highShelf, 9000, 1.5) }), makeEffect (F::clarity, { { "attack", 35 }, { "presence", 1.5 }, { "harmonics", 8 } }), makeEffect (F::compressor, { { "threshold", -18 }, { "ratio", 2 }, { "attack", 20 }, { "release", 120 }, { "makeup", 1 } }) } },
        { "Deep bayan", "Tabla", { makeEffect (F::bass, { { "freq", 80 }, { "boost", 6 }, { "harmonics", 35 }, { "subcut", 30 } }), makeEffect (F::eq, {}, { makeBand (B::bell, 240, -2.5, 1.2), makeBand (B::bell, 2800, 1, 1) }), makeEffect (F::compressor, { { "threshold", -20 }, { "ratio", 2.5 }, { "attack", 28 }, { "release", 180 }, { "makeup", 1.5 } }) } },
        { "Sharp dayan", "Tabla", { makeEffect (F::eq, {}, { makeBand (B::highPass, 55), makeBand (B::bell, 500, -2, 1), makeBand (B::bell, 4200, 2.5, 1) }), makeEffect (F::transient, { { "attack", 40 }, { "sustain", -12 } }), makeEffect (F::clarity, { { "freq", 2600 }, { "attack", 55 }, { "presence", 3 }, { "harmonics", 15 } }) } },
        { "Balanced tabla cover", "Tabla", { makeEffect (F::eq, {}, { makeBand (B::highPass, 34), makeBand (B::bell, 350, -2, 1), makeBand (B::bell, 1800, -1, 1.2), makeBand (B::highShelf, 8000, 1.5) }), makeEffect (F::bass, { { "boost", 2.5 }, { "harmonics", 18 } }), makeEffect (F::clarity, { { "attack", 28 }, { "presence", 1.5 }, { "harmonics", 6 } }), makeEffect (F::compressor, { { "threshold", -20 }, { "ratio", 2.8 }, { "attack", 14 }, { "release", 130 }, { "makeup", 2 } }), makeEffect (F::reverb, { { "mix", 12 }, { "decay", 1.1 } }) } },
        { "Punchy drums", "Drums", { makeEffect (F::transient, { { "attack", 35 }, { "sustain", -10 } }), makeEffect (F::compressor, { { "threshold", -16 }, { "ratio", 4 }, { "attack", 22 }, { "release", 90 }, { "makeup", 2 }, { "mix", 70 }, { "lowcut", 90 } }), makeEffect (F::eq, {}, { makeBand (B::lowShelf, 80, 2), makeBand (B::bell, 400, -3, 1), makeBand (B::highShelf, 8000, 2) }) } },
        { "Tight bass", "Bass and guitar", { makeEffect (F::eq, {}, { makeBand (B::highPass, 32), makeBand (B::bell, 250, -2, 1), makeBand (B::bell, 900, 1.5, 1) }), makeEffect (F::compressor, { { "threshold", -24 }, { "ratio", 4 }, { "attack", 12 }, { "release", 110 }, { "makeup", 4 } }), makeEffect (F::saturation, { { "drive", 6 }, { "mix", 30 } }) } },
        { "Acoustic guitar", "Bass and guitar", { makeEffect (F::eq, {}, { makeBand (B::highPass, 75), makeBand (B::bell, 220, -2.5, 1.2), makeBand (B::bell, 5000, 1.5, 0.8), makeBand (B::highShelf, 10000, 2) }), makeEffect (F::compressor, { { "threshold", -20 }, { "ratio", 2.5 }, { "attack", 18 }, { "release", 140 }, { "makeup", 2 } }), makeEffect (F::reverb, { { "mix", 10 }, { "decay", 1.3 } }) } },
        { "Electric guitar", "Bass and guitar", { makeEffect (F::eq, {}, { makeBand (B::highPass, 90), makeBand (B::bell, 2500, 1.5, 1), makeBand (B::lowPass, 9500) }), makeEffect (F::saturation, { { "drive", 10 }, { "colour", 1 }, { "mix", 40 } }), makeEffect (F::delay, { { "mix", 12 }, { "feedback", 25 } }) } },
        { "Crunch guitar amp", "Bass and guitar", { makeEffect (F::amp, { { "gain", 5.5 }, { "mid", 6 } }), makeEffect (F::room, { { "room", 1 }, { "mix", 14 } }) } },
        { "Singing lead guitar", "Bass and guitar", { makeEffect (F::amp, { { "model", 2 }, { "gain", 6 }, { "cab", 3 }, { "mid", 6.5 }, { "treble", 5.5 } }), makeEffect (F::delay, { { "mix", 16 }, { "feedback", 30 }, { "sync", 7 } }), makeEffect (F::room, { { "room", 2 }, { "mix", 16 } }) } },
        { "Bass amp", "Bass and guitar", { makeEffect (F::amp, { { "model", 3 }, { "gain", 4 }, { "cab", 4 }, { "bass", 6 } }), makeEffect (F::compressor, { { "threshold", -20 }, { "ratio", 3 }, { "makeup", 2 } }) } },
        { "Wide pad", "Keys and synths", { makeEffect (F::eq, {}, { makeBand (B::highPass, 120), makeBand (B::bell, 350, -2, 1) }), makeEffect (F::chorus, { { "mix", 35 } }), makeEffect (F::width, { { "width", 150 }, { "monobelow", 150 } }), makeEffect (F::reverb, { { "mix", 25 }, { "decay", 3 }, { "size", 1.2 } }) } },
        { "Hall send", "Buses", { makeEffect (F::reverb, { { "mix", 100 }, { "decay", 2.6 }, { "size", 1.2 }, { "predelay", 28 }, { "lowcut", 220 } }) } },
        { "Concert hall send", "Buses", { makeEffect (F::room, { { "room", 4 }, { "mix", 100 }, { "predelay", 15 } }) } },
        { "Echo send", "Buses", { makeEffect (F::delay, { { "mix", 100 }, { "feedback", 40 }, { "mode", 1 } }) } },
        { "Bus glue", "Buses", { makeEffect (F::compressor, { { "threshold", -16 }, { "ratio", 2 }, { "knee", 8 }, { "attack", 30 }, { "release", 180 }, { "makeup", 1 }, { "lowcut", 80 } }) } },
        { "Gentle master", "Mastering", { makeEffect (F::compressor, { { "threshold", -14 }, { "ratio", 1.6 }, { "knee", 10 }, { "attack", 30 }, { "release", 220 }, { "makeup", 0.5 }, { "lowcut", 80 } }), makeEffect (F::limiter, { { "ceiling", -1 } }) } },
        { "Loud master", "Mastering", { makeEffect (F::eq, {}, { makeBand (B::highPass, 25), makeBand (B::lowShelf, 90, 1), makeBand (B::highShelf, 10000, 1.5) }), makeEffect (F::multiband), makeEffect (F::saturation, { { "drive", 3 }, { "mix", 40 } }), makeEffect (F::limiter, { { "gain", 5 }, { "ceiling", -1 }, { "release", 60 } }) } },
        { "Clean up a noisy recording", "Repair", { makeEffect (F::hum), makeEffect (F::denoise), makeEffect (F::eq, {}, { makeBand (B::highPass, 60) }) } },
        { "Rescue a damaged recording", "Repair", { makeEffect (F::declip), makeEffect (F::declick), makeEffect (F::hum), makeEffect (F::denoise) } },
    };
    return all;
}
} // namespace yosegi
