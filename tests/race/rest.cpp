// What the engine asks for from files that are not built here.
#include "core/Media.h"
#include <cstdlib>
namespace yosegi { juce::File Folders::home() { const auto* set = std::getenv ("YOSEGI_HOME"); const juce::File f (set ? set : "/tmp/yosegi-race-home"); f.createDirectory(); return f; } /* as in Media.cpp */ void Job::check() const { for (;; juce::Thread::sleep (30)) { if (cancelled && cancelled()) throw Cancelled(); if (! paused || ! paused()) return; } } std::shared_ptr<void> keepInPlace (const juce::File&) { return {}; } }
