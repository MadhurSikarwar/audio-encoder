#pragma once
#include "Media.h"

namespace yosegi
{
struct SeparationModel { const char* key; const char* label; const char* note; std::vector<const char*> stems; };
const std::vector<SeparationModel>& separationModels();

/** Whether Demucs can run here, and on what. Slow the first time, so call it from a job. */
struct SeparationSupport { bool ready = false; String gpu, problem; };
SeparationSupport separationSupport();
/** A script that comes with the program. */
juce::File helperFile (const String& name);

enum class Device { automatic, gpu, cpu };
struct Stem { String name; Source source; };
struct Separation { std::vector<Stem> stems; String device; bool cached = false; };
/** The Python that separation runs in: the one that YOSEGI_PYTHON names, else the one in YOSEGI_HOME, else the one in the user's folder. */
juce::File separationPython();
/** True when the stem that a project names was made from this recording, by the model it says. It then counts as used. */
bool stemFits (const Media& stem, const Media& parent, int rate);
/** Deletes the stems and edited clips that were used longest ago until the rest fits. What was used in the last twelve hours stays. Called before a project is open, because Windows deletes files even while they are played. */
void trimCache (int64 mostBytes);
/** Runs the Demucs neural network in a background program. Results are kept, so repeating a song is instant. */
Separation separate (const Source&, int rate, const String& model, Device, int passes, const Job&);
} // namespace yosegi
