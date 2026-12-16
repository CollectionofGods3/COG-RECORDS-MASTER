// Thin CLI adapter around the shared, in-process mastering engine.
#include "../engine/MasteringEngine.h"
#include <cstdio>

int main (int argc, char** argv)
{
    juce::StringArray args;
    for (int i = 1; i < argc; ++i) args.add (juce::String::fromUTF8 (argv[i]));
    const auto result = apex::engine::runMastering (args);
    const auto output = result.output.toUTF8();
    const auto errors = result.error.toUTF8();
    std::fwrite (output.getAddress(), 1, output.sizeInBytes() - 1, stdout);
    std::fwrite (errors.getAddress(), 1, errors.sizeInBytes() - 1, stderr);
    return result.exitCode;
}
