#include "Helpers.h"

/** A part of a test that has to be a program of its own. In processes.cpp. */
int child (const juce::StringArray&);

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init; if (argc > 1 && juce::String (argv[1]).startsWith ("child:")) { juce::StringArray a; for (int i = 1; i < argc; ++i) a.add (juce::String::fromUTF8 (argv[i])); return child (a); }
    // Tests keep their cache to themselves.
    _putenv_s ("YOSEGI_HOME", yosegi::test::tempDir().getChildFile ("home").getFullPathName().toRawUTF8());
    return yosegi::test::runAll (argc > 1 ? argv[1] : "");
}
