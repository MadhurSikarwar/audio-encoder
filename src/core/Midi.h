#pragma once
#include "Tempo.h"

namespace yosegi
{
/** A message in one block of audio, `offset` samples after its start. The channel is left out. */
struct MidiMessage { int offset = 0; juce::uint8 status = 0, a = 0, b = 0; };
struct MidiBlock
{
    std::array<MidiMessage, 1024> events; int count = 0;
    void add (int offset, int status, int a, int b) { if (count < (int) events.size()) events[(size_t) count++] = { offset, (juce::uint8) status, (juce::uint8) a, (juce::uint8) b }; }
};

/** A message with its place on the timeline. */
struct TimedMessage { int64 frame = 0; juce::uint8 status = 0, a = 0, b = 0; };
/** Everything the MIDI clips of a track play, in order. A note counts when it starts inside its clip, and ends with it at the latest. */
struct MidiPart
{
    struct Sounding { int64 on, off; int pitch, velocity; };
    std::vector<TimedMessage> events; std::vector<Sounding> notes;
    /** How hard the note of this pitch was struck that sounds at a frame, or 0. The one that began last counts. It takes a few dozen steps however many notes there are, so the sound thread can ask after a jump. */
    int sounding (int pitch, int64 at) const;
    /** For each pitch its notes in order, and for each of those the nearest one before that ends later. */ struct Link { int64 on, off; int velocity, outer; }; std::array<std::vector<Link>, 128> byPitch;
};
std::shared_ptr<const MidiPart> midiPart (const Track&);

/** Pairs note-ons with note-offs. Notes still held end at `end`. */
void collectNotes (const std::vector<TimedMessage>&, int64 end, std::vector<Note>& notes, std::vector<Control>& controls);
/** Moves note starts toward the nearest line of a grid of `beats`. Strength 1 puts them exactly on it. Lengths stay. */
void quantise (Clip&, const std::vector<int>& which, const TempoMap&, double beats, double strength, double swing = 0);
/** After the tempo has changed, moves MIDI clips and their notes to the same bars and beats as before. */
void followTempo (Project&, const TempoMap& before);
/** Puts recorded messages on a track: into the MIDI clip that is there, or into a new one that covers whole bars. Returns the clip's id. */
String placeMidi (Project&, const String& trackId, const std::vector<TimedMessage>&, int64 start, int64 end);

struct MidiFileTrack { String name; Clip clip; bool drums = false; };
/** Reads a .mid file. Tempo changes are set on the project when it has none of its own. Throws when the file cannot be read. */
std::vector<MidiFileTrack> readMidi (const juce::File&, Project&);
void writeMidi (const Project&, const juce::File&);

inline String noteName (int pitch) { static const char* n[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" }; return n[((pitch % 12) + 12) % 12] + String (pitch / 12 - 1); }
/** True for tracks that play notes rather than recordings. */
inline bool playsNotes (const Track& t) { return t.kind == Track::Kind::instrument; }
inline bool holdsClips (const Track& t) { return t.kind == Track::Kind::audio || t.kind == Track::Kind::instrument; }
} // namespace yosegi
