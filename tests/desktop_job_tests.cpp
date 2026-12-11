#include "../Source/desktop/MasteringJob.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

static void require (bool ok, const char* message)
{
    if (! ok) { std::fprintf (stderr, "FAIL: %s\n", message); std::exit (1); }
}

int main (int argc, char** argv)
{
    require (argc == 2, "expected CLI path");
    const juce::File cli (juce::String::fromUTF8 (argv[1]));
    require (cli.existsAsFile(), "CLI missing");
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                         .getNonexistentChildFile ("Apex desktop test", {}, false);
    require (dir.createDirectory().wasOk(), "create temporary directory");
    struct Cleanup { juce::File dir; ~Cleanup() { dir.deleteRecursively(); } } cleanup { dir };
    const auto input = dir.getChildFile ("input song & mix.wav");
    const auto output = dir.getChildFile ("my mastered song.wav");

    // One second of little-endian 16-bit mono WAV at 48 kHz.
    {
        auto stream = input.createOutputStream();
        require (stream != nullptr && ! stream->failedToOpen(), "open fixture");
        constexpr int samples = 48000;
        stream->write ("RIFF", 4); stream->writeInt (36 + samples * 2); stream->write ("WAVEfmt ", 8);
        stream->writeInt (16); stream->writeShort (1); stream->writeShort (1); stream->writeInt (48000);
        stream->writeInt (96000); stream->writeShort (2); stream->writeShort (16);
        stream->write ("data", 4); stream->writeInt (samples * 2);
        for (int i = 0; i < samples; ++i)
            stream->writeShort ((short) (std::sin (2 * 3.141592653589793 * 440 * i / 48000) * 5000));
        stream->flush();
        require (stream->getStatus().wasOk(), "write fixture");
    }

    auto missing = apex::desktop::runMastering (dir.getChildFile ("missing-engine"), input, output, "Transparent", "-14");
    require (! missing.started, "missing engine must be reported");

    require (output.replaceWithText ("do not replace"), "create sentinel");
    auto blocked = apex::desktop::runMastering (cli, input, output, "Transparent", "-14");
    require (blocked.started && blocked.exitCode != 0, "existing output must be rejected");
    require (output.loadFileAsString() == "do not replace", "existing output changed");
    require (output.deleteFile(), "delete sentinel");

    auto success = apex::desktop::runMastering (cli, input, output, "Transparent", "-14");
    if (! success.started || success.exitCode != 0)
        std::fprintf (stderr, "%s\n", success.output.toRawUTF8());
    require (success.started && success.exitCode == 0 && output.existsAsFile(), "mastering job failed");
    require (success.output.contains ("Distribution check"), "report missing");
    require (input.existsAsFile(), "source file removed");
    std::puts ("Desktop mastering job tests passed");
}
