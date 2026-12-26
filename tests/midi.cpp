#include "Helpers.h"
#include "core/Edit.h"
#include "core/Midi.h"

using namespace yosegi;
using namespace yosegi::test;

static Track notesOn (std::vector<Note> notes, Effect e, int64 length = SR * 4) { auto t = makeTrack ("keys", 0, Track::Kind::instrument); t.effects = { std::move (e) }; Clip c; c.id = newId(); c.midi = true; c.length = length; c.notes = std::move (notes); t.clips = { c }; return t; }
static double pitchNear (const Audio& a, int64 from, double hz) { double best = 0, top = -999; for (double c = -60; c <= 60; c += 2) { const double f = hz * std::pow (2, c / 1200), v = a.toneDb (f, from, from + SR / 2); if (v > top) { top = v; best = f; } } return 1200 * std::log2 (best / hz); }

TEST ("every built-in sound plays in tune, starts on time and ends")
{
    for (int k = 0; k < 8; ++k)
    {
        Project p; p.add (notesOn ({ { SR / 2, SR, k == 7 ? 38 : 57, 100 } }, makeEffect (FxType::synth, { { "sound", k } }))); const auto a = bounce (p, 0, SR * 4); CHECK (a.level (0, SR / 2 - 10) < -200); int64 first = 0; while (first < a.frames() && std::abs (a.at (first)) < 1e-4) ++first; CHECK (first >= SR / 2 && first < SR / 2 + SR / 100);
        const double l = a.level (SR * 6 / 10, SR * (k == 7 ? 7 : 9) / 10); yosegi::test::check (l > -40 && l < -8, "level", __FILE__, __LINE__, std::to_string (k) + ": " + std::to_string (l)); if (k < 7) yosegi::test::check (std::abs (pitchNear (a, SR * 7 / 10, 220)) <= 8, "in tune", __FILE__, __LINE__, std::to_string (k) + ": " + std::to_string (pitchNear (a, SR * 7 / 10, 220))); CHECK (a.level (SR * 7 / 2, SR * 4) < -70);
    }
}
TEST ("notes play inside their clip only, and carry on when playback starts in the middle")
{
    auto t = notesOn ({ { 0, SR, 69, 100 }, { SR * 2, SR, 69, 100 } }, makeEffect (FxType::synth, { { "sound", 1 }, { "release", 10 } })); auto& c = t.clips[0]; c.start = SR; c.offset = SR * 3 / 2; c.length = SR; Project p; p.add (t); auto a = bounce (p, 0, SR * 4); CHECK (a.level (0, SR * 3 / 2 - 100) < -200); CHECK (a.level (SR * 3 / 2 + 2400, SR * 2 - 100) > -40); CHECK (a.level (SR * 2 + 4800, SR * 4) < -100);
    // Starting halfway through a long note still sounds it: the render below begins two seconds before its range at most.
    Project q; q.add (notesOn ({ { 0, SR * 9, 69, 100 } }, makeEffect (FxType::synth, { { "sound", 1 } }), SR * 10)); CHECK (bounce (q, SR * 6, SR * 7).level (0, SR) > -40); CHECK (bounce (q, SR * 6, SR * 7, "master", true).level (0, SR) > -40); // comparing with the original does not silence instruments
}
TEST ("the pedal holds notes, the wheel bends them, and a sampler transposes")
{
    auto t = notesOn ({ { 0, SR / 10, 69, 100 } }, makeEffect (FxType::synth, { { "sound", 1 }, { "release", 10 } })); t.clips[0].controls = { { 0, 0xb0, 64, 127 }, { SR * 2, 0xb0, 64, 0 }, { SR, 0xe0, 127, 127 } }; Project p; p.add (t); const auto a = bounce (p, 0, SR * 4); CHECK (a.level (SR / 2, SR) > -40); CHECK (a.level (SR * 2 + 4800, SR * 3) < -100); CHECK (a.toneDb (493.9, SR * 5 / 4, SR * 7 / 4) > a.toneDb (440, SR * 5 / 4, SR * 7 / 4) + 20);
    auto e = makeEffect (FxType::sampler, { { "touch", 0 } }); e.impulse = makeSource (SR * 2, 1, tone (300, 0.5)); Project q; q.add (notesOn ({ { 0, SR, 60, 100 }, { SR * 2, SR / 2, 72, 100 } }, e)); const auto b = bounce (q, 0, SR * 4); CHECK_NEAR (b.toneDb (300, 4800, SR - 4800), gainToDb (0.5), 0.1); CHECK_NEAR (b.toneDb (600, SR * 2 + 2400, SR * 2 + SR / 2 - 2400), gainToDb (0.5), 0.3);
}
TEST ("quantising, tempo changes and MIDI files keep notes on their beats")
{
    Project p; p.bpm = 120; auto t = notesOn ({ { SR / 2 + 700, 5000, 60, 90 }, { SR - 900, 5000, 64, 80 } }, makeEffect (FxType::synth)); quantise (t.clips[0], { 0, 1 }, TempoMap (p), 0.5, 1); CHECK (t.clips[0].notes[0].start == SR / 2 && t.clips[0].notes[1].start == SR); const auto id = p.add (t).id;
    const TempoMap was (p); p.bpm = 60; p.tempos = { { SR * 4, 120, 4 } }; followTempo (p, was); const auto& c = p.track (id)->clips[0]; CHECK (c.notes[0].start == SR && c.notes[1].start == SR * 2 && c.notes[0].length == 10000); CHECK (c.length == SR * 4 + SR * 2);
    const auto f = tempDir().getChildFile ("song.mid"); p.edit (id)->clips[0].controls = { { SR, 0xb0, 64, 127 } }; writeMidi (p, f); Project q; const auto tracks = readMidi (f, q); CHECK (tracks.size() == 1 && tracks[0].name == "keys"); CHECK_NEAR (q.bpm, 60, 0.01); CHECK (q.tempos.size() == 1 && std::abs (q.tempos[0].frame - SR * 4) < 3); const auto& n = tracks[0].clip.notes; CHECK (n.size() == 2 && std::abs (n[0].start - SR) < 60 && n[0].pitch == 60 && n[0].velocity == 90 && std::abs (n[1].start - SR * 2) < 60); CHECK (tracks[0].clip.controls.size() == 1);
    const auto back = projectFrom (juce::JSON::parse (juce::JSON::toString (toVar (p)))); CHECK (back.track (id)->clips[0].notes == p.track (id)->clips[0].notes && back.track (id)->clips[0].controls == p.track (id)->clips[0].controls && back.track (id)->kind == Track::Kind::instrument);
}
TEST ("realtime: a jump finds the notes that sound, however many there are")
{
    // The quick way against looking at all of them, with notes that lie in and across each other.
    juce::Random r (4); std::vector<Note> notes; for (int i = 0; i < 4000; ++i) notes.push_back ({ r.nextInt (SR * 60), 1 + (i % 50 == 0 ? r.nextInt (SR * 30) : r.nextInt (SR)), 30 + r.nextInt (12), 1 + r.nextInt (127) }); const auto p = midiPart (notesOn (notes, makeEffect (FxType::synth), SR * 100)); int wrong = 0, heard = 0; for (int k = 0; k < 3000; ++k) { const int64 at = r.nextInt (SR * 95); std::array<int, 128> want {}; for (auto& q : p->notes) if (q.on < at && q.off > at) want[(size_t) q.pitch] = q.velocity; for (int q = 0; q < 128; ++q) { wrong += p->sounding (q, at) != want[(size_t) q]; heard += want[(size_t) q] > 0; } } CHECK (wrong == 0 && heard > 5000);
    // Half a million notes, and a jump in every block.
    std::vector<Note> many; for (int i = 0; i < 500000; ++i) many.push_back ({ (int64) i * 90, 80, i % 128, 90 }); Project q; q.add (notesOn (many, makeEffect (FxType::synth), SR * 1000)); Engine e (SR); e.setProject (q); float L[kBlock], R[kBlock]; std::vector<double> ms; for (int k = 0; k < 400; ++k) { const auto t = std::chrono::steady_clock::now(); e.process ((int64) r.nextInt (SR * 900), kBlock, L, R); ms.push_back (std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t).count()); } std::sort (ms.begin(), ms.end()); printf ("     a jump among 500,000 notes: median %.3f, longest %.3f ms\n", ms[200], ms.back()); CHECK (ms[380] < 1.0 || watchedBuild);
}
TEST ("untrusted: a MIDI file with a tempo and a length that cannot be")
{
    // A header, and one track with a tempo in microseconds, a note after `wait` ticks, and its end.
    auto file = [] (const char* name, juce::uint32 tempo, juce::uint32 wait, int numerator = 4, int velocity = 100) { juce::MemoryOutputStream t; auto vary = [&t] (juce::uint32 v) { juce::uint8 b[5]; int n = 0; do b[n++] = v & 127; while (v >>= 7); while (--n >= 0) t.writeByte ((char) (b[n] | (n ? 128 : 0))); }; auto bytes = [&t] (std::initializer_list<int> l) { for (int x : l) t.writeByte ((char) x); }; bytes ({ 0, 0xff, 0x51, 3, (int) (tempo >> 16), (int) (tempo >> 8) & 255, (int) tempo & 255, 0, 0xff, 0x58, 4, numerator, 0, 24, 8 }); vary (wait); bytes ({ 0x90, 60, velocity }); vary (480); bytes ({ 0x80, 60, 0, 0, 0xff, 0x2f, 0 }); juce::MemoryOutputStream o; o.write ("MThd", 4); o.writeIntBigEndian (6); o.writeShortBigEndian (0); o.writeShortBigEndian (1); o.writeShortBigEndian (1); o.write ("MTrk", 4); o.writeIntBigEndian ((int) t.getDataSize()); o << t.getMemoryBlock(); const auto f = tempDir().getChildFile (name); f.replaceWithData (o.getData(), o.getDataSize()); return f; };
    for (juce::uint32 tempo : { 0u, 1u, 0xffffffu }) { Project p; const auto t = readMidi (file ("tempo.mid", tempo, 4, 255), p); CHECK (p.bpm >= 1 && p.bpm <= 999 && p.beatsPerBar >= 1 && p.beatsPerBar <= 32); CHECK (t.size() == 1 && t[0].clip.notes.size() == 1 && t[0].clip.length > 0 && t[0].clip.length < maxFrames); }
    { Project p; const auto t = readMidi (file ("loud.mid", 500000, 4, 4, 228), p); CHECK (t[0].clip.notes[0].velocity == 100); } // 228 is no velocity, and its last seven bits are 100
    String why; try { Project p; readMidi (file ("long.mid", 0xffffff, 0xfffffff), p); } catch (const std::exception& e) { why = e.what(); } CHECK (why.contains ("longer than"));
    // What was there stays until the new file is whole.
    Project p; p.bpm = 120; p.add (notesOn ({ { 0, 5000, 60, 90 } }, makeEffect (FxType::synth))); const auto f = tempDir().getChildFile ("kept.mid"); f.replaceWithText ("before"); { juce::FileInputStream held (f); bool threw = false; try { writeMidi (p, f); } catch (const std::exception&) { threw = true; } CHECK (threw == (f.loadFileAsString() == "before")); } writeMidi (p, f); CHECK (f.loadFileAsString().startsWith ("MThd")); CHECK (tempDir().findChildFiles (juce::File::findFiles, false, "kept*").size() == 1);
}
TEST ("recorded notes go into the clip that is there, or a new one of whole bars")
{
    Project p; p.bpm = 120; const auto id = p.add (makeTrack ("keys", 0, Track::Kind::instrument)).id; const auto a = placeMidi (p, id, { { SR * 5 / 2, 0x90, 60, 100 }, { SR * 3, 0x80, 60, 0 }, { SR * 7 / 2, 0x90, 64, 70 } }, SR * 5 / 2, SR * 15 / 4); const auto* c = p.clip (a).second; CHECK (c != nullptr); CHECK (c->start == SR * 2 && c->length == SR * 2); CHECK (c->notes.size() == 2 && c->notes[0].start == SR / 2 && c->notes[0].length == SR / 2 && c->notes[1].length == SR / 4);
    const auto b = placeMidi (p, id, { { SR * 3, 0x90, 67, 100 }, { SR * 3 + 100, 0x80, 67, 0 } }, SR * 2, SR * 4); CHECK (a == b && p.track (id)->clips.size() == 1 && p.clip (a).second->notes.size() == 3);
}
