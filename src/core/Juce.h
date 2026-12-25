#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#if defined (_WIN32) // the engine is also built without a window, to look for races
 #include <juce_audio_processors/juce_audio_processors.h>
#endif
#include <juce_core/juce_core.h>

#include <array>
#include <atomic>
#include <cmath>
#include <complex>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>
