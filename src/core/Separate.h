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
/** Runs the Demucs neural network in a background program. Results are kept, so repeating a song is instant. */
Separation separate (const Source&, int rate, const String& model, Device, int passes, const Job&);
} // namespace yosegi
