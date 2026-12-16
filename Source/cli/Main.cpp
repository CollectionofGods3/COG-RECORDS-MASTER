// Thin CLI adapter around the shared, in-process mastering engine.
#include "../engine/MasteringEngine.h"
#include <cstdio>

#if JUCE_WINDOWS
 #include <windows.h>
 #include <shellapi.h>
#endif

int main (int argc, char** argv)
{
    juce::StringArray args;
#if JUCE_WINDOWS
    // The ANSI argv cannot round-trip non-ASCII paths (e.g. a temp file named
    // "song ü & mix.mp3"), so rebuild the arguments from the wide command
    // line the same way JUCEApplicationBase does.
    int wideArgc = 0;
    if (wchar_t** wideArgv = CommandLineToArgvW (GetCommandLineW (), &wideArgc))
    {
        args = juce::StringArray (wideArgv + 1, wideArgc - 1);
        LocalFree (wideArgv);
    }
    else
#endif
    for (int i = 1; i < argc; ++i) args.add (juce::String::fromUTF8 (argv[i]));
    const auto result = apex::engine::runMastering (args);
    const auto output = result.output.toUTF8();
    const auto errors = result.error.toUTF8();
    std::fwrite (output.getAddress(), 1, output.sizeInBytes() - 1, stdout);
    std::fwrite (errors.getAddress(), 1, errors.sizeInBytes() - 1, stderr);
    return result.exitCode;
}
