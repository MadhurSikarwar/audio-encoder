#include "Helpers.h"

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    // Tests keep their cache to themselves.
    _putenv_s ("SANGAM_HOME", sg::test::tempDir().getChildFile ("home").getFullPathName().toRawUTF8());
    return sg::test::runAll (argc > 1 ? argv[1] : "");
}
