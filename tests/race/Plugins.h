#pragma once
#include "Jobs.h"
#include "core/Engine.h"
#include "core/Midi.h"
#include <juce_events/juce_events.h>
#include <random>

// Stands in for src/app/Plugins.h, which needs windows and plugins. Audio.h finds this one first, because build.sh lays both in one folder.
namespace yosegi { class Plugins : public PluginFactory { public: std::unique_ptr<Processor> create (const Effect&, double) override { return {}; } void closeAll() {} }; }
