#include "Helpers.h"

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    // Tests keep their cache to themselves.
    _putenv_s ("YOSEGI_HOME", yosegi::test::tempDir().getChildFile ("home").getFullPathName().toRawUTF8());
    return yosegi::test::runAll (argc > 1 ? argv[1] : "");
}
