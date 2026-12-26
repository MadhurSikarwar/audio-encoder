#include "Midi.h"
#include "Dsp.h"

namespace yosegi
{
std::shared_ptr<const MidiPart> midiPart (const Track& t)
{
    auto p = std::make_shared<MidiPart>();
    for (auto& c : t.clips)
    {
        if (! c.midi) continue; const int64 origin = c.start - c.offset;
        for (auto& n : c.notes) { const int64 on = origin + n.start; if (on < c.start || on >= c.end()) continue; p->notes.push_back ({ on, std::min (c.end(), on + std::max<int64> (1, n.length)), n.pitch, juce::jlimit (1, 127, juce::roundToInt (n.velocity * dbToGain (c.gainDb))) }); }
        for (auto& k : c.controls) if (const int64 f = origin + k.frame; f >= c.start && f < c.end()) p->events.push_back ({ f, k.status, k.a, k.b });
    }
    for (auto& n : p->notes) { p->events.push_back ({ n.on, 0x90, (juce::uint8) n.pitch, (juce::uint8) n.velocity }); p->events.push_back ({ n.off, 0x80, (juce::uint8) n.pitch, 0 }); }
    // At the same moment a note ends before the next begins, and controllers come before notes.
    auto rank = [] (const TimedMessage& m) { return m.status == 0x80 ? 0 : m.status == 0x90 ? 2 : 1; }; std::stable_sort (p->events.begin(), p->events.end(), [&] (auto& a, auto& b) { return a.frame != b.frame ? a.frame < b.frame : rank (a) < rank (b); }); std::sort (p->notes.begin(), p->notes.end(), [] (auto& a, auto& b) { return a.on < b.on; });
    for (auto& n : p->notes) { auto& all = p->byPitch[(size_t) juce::jlimit (0, 127, n.pitch)]; int outer = (int) all.size() - 1; while (outer >= 0 && all[(size_t) outer].off <= n.off) outer = all[(size_t) outer].outer; all.push_back ({ n.on, n.off, n.velocity, outer }); } return p;
}
int MidiPart::sounding (int pitch, int64 at) const
{
    const auto& all = byPitch[(size_t) juce::jlimit (0, 127, pitch)]; auto i = (int) (std::lower_bound (all.begin(), all.end(), at, [] (auto& n, int64 f) { return n.on < f; }) - all.begin()) - 1; for (int steps = 0; i >= 0 && steps < 1000; ++steps, i = all[(size_t) i].outer) if (all[(size_t) i].off > at) return all[(size_t) i].velocity; return 0;
}

void collectNotes (const std::vector<TimedMessage>& in, int64 end, std::vector<Note>& notes, std::vector<Control>& controls)
{
    std::array<int, 128> open; open.fill (-1); auto close = [&] (int pitch, int64 at) { if (auto& o = open[(size_t) pitch]; o >= 0) { const auto from = notes[(size_t) o].start; notes[(size_t) o].length = std::max<int64> (1, (at < from ? std::max (end, from + 1) : at) - from); o = -1; /* let go after a loop went round: it lasts to the end */ } };
    for (auto& m : in)
    {
        const int kind = m.status & 0xf0, pitch = m.a & 127;
        if (kind == 0x90 && m.b > 0) { close (pitch, m.frame); open[(size_t) pitch] = (int) notes.size(); notes.push_back ({ m.frame, 1, pitch, m.b }); }
        else if (kind == 0x80 || kind == 0x90) close (pitch, m.frame);
        else if (kind == 0xb0 || kind == 0xd0 || kind == 0xe0) { if (kind == 0xb0 && m.a >= 120) continue; controls.push_back ({ m.frame, (juce::uint8) kind, m.a, m.b }); }
    }
    for (int i = 0; i < 128; ++i) close (i, end);
}

void quantise (Clip& c, const std::vector<int>& which, const TempoMap& tempo, double beats, double strength, double swing)
{
    if (tempo.empty() || beats <= 0) return; const int64 origin = c.start - c.offset;
    for (int i : which)
    {
        if (i < 0 || i >= (int) c.notes.size()) continue; auto& n = c.notes[(size_t) i]; const double at = tempo.beats ((double) (origin + n.start)), line = std::round (at / beats); double to = line * beats; if (((int64) line & 1) != 0) to += swing * beats / 3;
        n.start = (int64) std::llround (tempo.frame (at + (to - at) * strength)) - origin;
    }
}

void followTempo (Project& p, const TempoMap& before)
{
    const TempoMap after (p); if (before.empty() || after.empty() || before == after) return; auto move = [&] (int64 f) { return (int64) std::llround (after.frame (before.beats ((double) f))); };
    std::vector<String> ids; for (auto& t : p.tracks) if (std::any_of (t->clips.begin(), t->clips.end(), [] (auto& c) { return c.midi; })) ids.push_back (t->id);
    for (auto& id : ids) for (auto& c : p.edit (id)->clips)
    {
        if (! c.midi) continue; const int64 was = c.start - c.offset, end = move (c.end()), origin = move (was); for (auto& n : c.notes) { const int64 a = move (was + n.start), b = move (was + n.start + n.length); n.start = a - origin; n.length = std::max<int64> (1, b - a); } for (auto& k : c.controls) k.frame = move (was + k.frame) - origin;
        const int64 start = std::max<int64> (0, move (c.start)); c.offset = start - origin; c.length = std::max<int64> (1, end - start); c.start = start;
    }
}

static Clip midiClip (const String& name, int64 start, int64 length) { Clip c; c.id = newId(); c.name = name; c.midi = true; c.start = start; c.length = length; return c; }

String placeMidi (Project& p, const String& trackId, const std::vector<TimedMessage>& in, int64 start, int64 end)
{
    std::vector<Note> notes; std::vector<Control> controls; collectNotes (in, end, notes, controls); auto* t = p.edit (trackId); if (t == nullptr || (notes.empty() && controls.empty())) return {}; int64 first = std::numeric_limits<int64>::max(), last = 0; for (auto& n : notes) { n.start = std::max<int64> (0, n.start); first = std::min (first, n.start); last = std::max (last, n.start + n.length); } for (auto& c : controls) { first = std::min (first, std::max<int64> (0, c.frame)); last = std::max (last, c.frame + 1); }
    Clip* into = nullptr; for (auto& c : t->clips) if (c.midi && c.start < last && c.end() > first) { into = &c; break; }
    if (into == nullptr)
    {
        const TempoMap m (p); int64 a = std::min (start, first), b = last; if (! m.empty()) { a = (int64) std::llround (m.frameOf (m.position ((double) first).bar)); b = (int64) std::llround (m.frameOf (m.position ((double) last - 1).bar + 1)); } a = std::max<int64> (0, a); t->clips.push_back (midiClip (t->name, a, std::max<int64> (1, b - a))); into = &t->clips.back();
    }
    if (first < into->start) { into->offset -= into->start - first; into->length += into->start - first; into->start = first; } into->length = std::max (into->length, last - into->start);
    const int64 origin = into->start - into->offset; for (auto& n : notes) { n.start -= origin; into->notes.push_back (n); } for (auto& c : controls) { c.frame -= origin; into->controls.push_back (c); } return into->id;
}

std::vector<MidiFileTrack> readMidi (const juce::File& f, Project& p)
{
    juce::FileInputStream in (f); juce::MidiFile file; if (! in.openedOk() || ! file.readFrom (in)) throw std::runtime_error (("This MIDI file cannot be read: " + f.getFileName()).toStdString()); const int ppq = file.getTimeFormat(); if (ppq <= 0) throw std::runtime_error ("MIDI files timed in film frames are not supported");
    struct Change { double tick, bpm; }; std::vector<Change> tempo; int perBar = 4; /* the same limits as in a project: a file can hold a tempo of nothing, or of sixty million */ auto bpmOf = [] (double secs) { return secs > 0 ? juce::jlimit (1.0, 999.0, 60 / secs) : 120.0; }; for (int i = 0; i < file.getNumTracks(); ++i) for (auto* e : *file.getTrack (i)) { if (e->message.isTempoMetaEvent()) tempo.push_back ({ e->message.getTimeStamp(), bpmOf (e->message.getTempoSecondsPerQuarterNote()) }); else if (e->message.isTimeSignatureMetaEvent()) { int n, d; e->message.getTimeSignatureInfo (n, d); if (e->message.getTimeStamp() == 0) perBar = juce::jlimit (1, 32, n * 4 / std::max (1, d)); } }
    std::stable_sort (tempo.begin(), tempo.end(), [] (auto& a, auto& b) { return a.tick < b.tick; }); if (tempo.empty() || tempo.front().tick > 0) tempo.insert (tempo.begin(), { 0, 120 });
    if (p.bpm <= 0) { p.bpm = tempo[0].bpm; p.beatsPerBar = perBar; p.beatOffset = 0; p.tempos.clear(); double at = 0; for (size_t i = 1; i < tempo.size(); ++i) { at += (tempo[i].tick - tempo[i - 1].tick) / ppq * 60 / tempo[i - 1].bpm * p.sampleRate; if (at > (double) maxFrames) break; if (tempo[i].bpm != tempo[i - 1].bpm) p.tempos.push_back ({ (int64) std::llround (at), tempo[i].bpm, perBar }); } }
    // Notes keep their beats, whatever tempo the project has. Beats are counted directly, since a change inside a bar would start a new one.
    const TempoMap map (p); auto frame = [&] (double tick) { return (int64) std::llround (map.frame (tick / ppq)); }; std::vector<MidiFileTrack> out;
    for (int i = 0; i < file.getNumTracks(); ++i)
    {
        std::map<int, std::vector<TimedMessage>> channels; String name; double last = 0; for (auto* e : *file.getTrack (i)) { const auto& m = e->message; if (m.isTrackNameEvent()) name = m.getTextFromTextMetaEvent(); if (m.getChannel() == 0 || m.getRawDataSize() < 2) continue; const auto* d = m.getRawData(); channels[m.getChannel()].push_back ({ frame (m.getTimeStamp()), (juce::uint8) (d[0] & 0xf0), (juce::uint8) (d[1] & 127), (juce::uint8) (m.getRawDataSize() > 2 ? d[2] & 127 : 0) }); last = std::max (last, m.getTimeStamp()); }
        if (! (map.frame (last / ppq) < (double) maxFrames)) throw std::runtime_error (("This MIDI file is longer than anybody can play: " + f.getFileName()).toStdString());
        for (auto& [channel, events] : channels)
        {
            MidiFileTrack t; t.drums = channel == 10; t.name = name.isNotEmpty() ? name : f.getFileNameWithoutExtension() + (file.getNumTracks() * channels.size() > 1 ? " " + String ((int) out.size() + 1) : String()); t.clip = midiClip (t.name, 0, 1); collectNotes (events, frame (last), t.clip.notes, t.clip.controls); if (t.clip.notes.empty()) continue;
            int64 end = 1; for (auto& n : t.clip.notes) end = std::max (end, n.start + n.length); t.clip.length = std::max<int64> (1, (int64) std::llround (map.frameOf (map.position ((double) end - 1).bar + 1))); out.push_back (std::move (t));
        }
    }
    if (out.empty()) throw std::runtime_error ("There are no notes in this MIDI file"); return out;
}

void writeMidi (const Project& p, const juce::File& f)
{
    Project q = p; if (q.bpm <= 0) q.bpm = 120; const TempoMap map (q); constexpr int ppq = 960; const double zero = map.beats (0); auto tick = [&] (int64 frame) { return std::max (0.0, std::round ((map.beats ((double) frame) - zero) * ppq)); }; juce::MidiFile file; file.setTicksPerQuarterNote (ppq); juce::MidiMessageSequence head;
    bool first = true; for (auto& part : map.all()) { auto m = juce::MidiMessage::tempoMetaEvent (juce::roundToInt (60e6 / part.bpm)); m.setTimeStamp (first ? 0 : tick (part.start)); head.addEvent (m); auto s = juce::MidiMessage::timeSignatureMetaEvent (part.perBar, 4); s.setTimeStamp (first ? 0 : tick (part.start)); head.addEvent (s); first = false; } file.addTrack (head); int channel = 0;
    for (auto& t : q.tracks)
    {
        if (! playsNotes (*t)) continue; juce::MidiMessageSequence s; auto n = juce::MidiMessage::textMetaEvent (3, t->name); n.setTimeStamp (0); s.addEvent (n); channel = channel % 16 + 1; if (channel == 10) ++channel; const auto part = midiPart (*t); for (auto& e : part->events) { juce::MidiMessage m = e.status == 0xd0 ? juce::MidiMessage (0xd0 | (channel - 1), e.a) : juce::MidiMessage (e.status | (channel - 1), e.a, e.b); m.setTimeStamp (tick (e.frame)); s.addEvent (m); } s.updateMatchedPairs(); file.addTrack (s);
    }
    // The file from before stays until the new one is whole.
    const juce::TemporaryFile t (f); { juce::FileOutputStream o (t.getFile()); if (! o.openedOk() || ! file.writeTo (o) || (o.flush(), o.getStatus().failed())) throw std::runtime_error ("The MIDI file could not be written"); } if (! t.overwriteTargetFileWithTemporary()) throw std::runtime_error ("The MIDI file could not be written");
}
} // namespace yosegi
