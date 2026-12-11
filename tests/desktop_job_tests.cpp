#include "../Source/desktop/MasteringJob.h"
#include "../Source/desktop/MasteringReport.h"
#include "../Source/desktop/Feedback.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

static void require (bool ok, const char* message)
{
    if (! ok) { std::fprintf (stderr, "FAIL: %s\n", message); std::exit (1); }
}

int main (int argc, char** argv)
{
    require (argc == 3, "expected CLI path and MP3 fixture");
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
    require (apex::desktop::validReport (success.report), "structured report missing");
    require (success.report.getProperty ("preset", "").toString() == "Transparent", "wrong preset in report");
    require ((int) success.report.getProperty ("bits", 0) == 24, "wrong bit depth in report");
    require (! success.output.contains ("APEX_MACHINE_REPORT:"), "machine data leaked into log");
    const auto summary = apex::desktop::makeSummary (success.report);
    require (summary.contains ("BEFORE AND AFTER") && summary.contains ("built-in stages, not third-party plugins"), "summary incomplete");
    require (summary.contains ("not a diagnosis of the mix"), "summary must state limits");
    juce::File summaryFile;
    require (apex::desktop::saveSummary (output, summary, summaryFile).wasOk(), "save summary");
    require (summaryFile.loadFileAsString() == summary, "summary contents");
    juce::File duplicate;
    require (apex::desktop::saveSummary (output, "replacement", duplicate).failed(), "summary must not overwrite");
    require (summaryFile.loadFileAsString() == summary, "original summary changed");
    require (input.existsAsFile(), "source file removed");

    // Exercise MP3 through the same subprocess and machine-report path as the UI.
    const juce::File mp3Fixture (juce::String::fromUTF8 (argv[2]));
    const auto mp3Input = dir.getChildFile ("input mp3 song.mp3");
    const auto mp3Output = dir.getChildFile ("mp3 mastered song.wav");
    require (mp3Fixture.copyFileTo (mp3Input), "copy MP3 fixture");
    juce::MemoryBlock mp3Original;
    require (mp3Input.loadFileAsData (mp3Original), "read MP3 fixture");
    const auto mp3Result = apex::desktop::runMastering (cli, mp3Input, mp3Output, "Transparent", "-14");
    if (! mp3Result.started || mp3Result.exitCode != 0)
        std::fprintf (stderr, "%s\n", mp3Result.output.toRawUTF8());
    require (mp3Result.started && mp3Result.exitCode == 0 && mp3Output.existsAsFile(), "MP3 desktop mastering failed");
    require (apex::desktop::validReport (mp3Result.report), "MP3 structured report missing");
    juce::MemoryBlock mp3After;
    require (mp3Input.loadFileAsData (mp3After) && mp3After == mp3Original, "MP3 input changed");

    const auto feedbackFile = dir.getChildFile ("feedback.json");
    apex::desktop::FeedbackStore store (feedbackFile);
    apex::desktop::FeedbackData data;
    require (store.load (data).wasOk() && data.automatic && data.entries.isEmpty(), "feedback defaults");
    int preset = 0, target = 0;
    require (! apex::desktop::FeedbackStore::recommend (data, preset, target), "no feedback should not recommend");
    require (store.record ({ 1, 1, 0, 1 }).failed(), "invalid rating accepted");
    require (store.record ({ 1, 1, 1, 2 }).wasOk() && store.record ({ 1, 1, 2, 2 }).wasOk(), "negative ratings");
    require (store.load (data).wasOk() && ! apex::desktop::FeedbackStore::recommend (data, preset, target), "negative ratings must not recommend a pair");
    require (store.record ({ 2, 3, 5, 1 }).wasOk(), "first rating");
    require (store.load (data).wasOk() && ! apex::desktop::FeedbackStore::recommend (data, preset, target), "one rating should not select settings");
    require (store.record ({ 2, 3, 4, 2 }).wasOk(), "second rating");
    require (store.load (data).wasOk() && apex::desktop::FeedbackStore::recommend (data, preset, target), "positive pair should be recommended");
    require (preset == 2 && target == 3, "wrong preferred settings");
    require (! feedbackFile.loadFileAsString().contains ("input song") && ! feedbackFile.loadFileAsString().contains ("mastered song"), "feedback must not store paths");
    require (store.setAutomatic (false).wasOk() && store.load (data).wasOk() && ! data.automatic, "opt-out did not persist");
    require (store.clear (false).wasOk() && store.load (data).wasOk() && data.entries.isEmpty() && ! data.automatic, "clear must preserve opt-out");
    require (feedbackFile.replaceWithText ("invalid json"), "make malformed feedback");
    require (store.record ({ 1, 1, 5, 1 }).failed(), "corrupt feedback must not be overwritten");
    require (feedbackFile.loadFileAsString() == "invalid json", "corrupt feedback unexpectedly changed");
    require (store.clear (false).wasOk() && store.load (data).wasOk() && data.entries.isEmpty() && ! data.automatic, "clear must recover malformed feedback");
    std::puts ("Desktop mastering job tests passed");
}
