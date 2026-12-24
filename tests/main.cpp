#include "Test.h"

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    return sg::test::runAll (argc > 1 ? argv[1] : "");
}
