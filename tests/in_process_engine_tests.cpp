#include "../Source/engine/MasteringEngine.h"
#include <cstdio>
#include <cstdlib>
#include <thread>

static void require (bool condition, const char* why)
{
    if (! condition) { std::fprintf (stderr, "FAIL: %s\n", why); std::exit (1); }
}

int main (int argc, char** argv)
{
    require (argc == 3, "expected CLI path and MP3 fixture");
    const juce::File cli (juce::String::fromUTF8 (argv[1]));
    const juce::File fixture (juce::String::fromUTF8 (argv[2]));
    require (cli.existsAsFile() && fixture.existsAsFile(), "fixture or CLI missing");
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                         .getNonexistentChildFile ("apex in-process engine", {}, false);
    require (dir.createDirectory().wasOk(), "create temporary directory");
    struct Cleanup { juce::File dir; ~Cleanup() { dir.deleteRecursively(); } } cleanup { dir };
    const auto input = dir.getChildFile (juce::String::fromUTF8 ("song ü & mix.mp3"));
    const auto one = dir.getChildFile ("preview one.wav");
    const auto two = dir.getChildFile ("preview two.wav");
    const auto viaCli = dir.getChildFile ("preview cli.wav");
    require (fixture.copyFileTo (input), "copy input");
    juce::MemoryBlock before, after;
    require (input.loadFileAsData (before), "read source");
    const auto args = [&] (const juce::File& destination) {
        return juce::StringArray { input.getFullPathName(), destination.getFullPathName(),
            "--preset", "Transparent", "--target", "-14", "--ceiling", "-1", "--bits", "24",
            "--no-overwrite", "--machine-report" };
    };
    apex::engine::MasteringResult first, second;
    std::thread a ([&] { first = apex::engine::runMastering (args (one)); });
    std::thread b ([&] { second = apex::engine::runMastering (args (two)); });
    a.join(); b.join();
    require (first.exitCode == 0 && second.exitCode == 0, "in-process renders failed");
    require (first.error.isEmpty() && second.error.isEmpty(), "unexpected render error");
    require (first.report.isObject() && first.report.getProperty ("preset", {}).toString() == "Transparent",
             "structured in-process report missing");
    require (first.output.contains ("Distribution check") && first.output.contains ("APEX_MACHINE_REPORT:"), "render log missing");
    juce::MemoryBlock renderedOne, renderedTwo;
    require (one.loadFileAsData (renderedOne) && two.loadFileAsData (renderedTwo) && renderedOne == renderedTwo,
             "independent concurrent renders differ");
    const auto blocked = apex::engine::runMastering (args (one));
    require (blocked.exitCode != 0 && blocked.error.contains ("already exists") && blocked.report.isVoid(),
             "existing file was not rejected");
    juce::MemoryBlock preserved;
    require (one.loadFileAsData (preserved) && renderedOne == preserved, "preview overwritten");
    const auto limitedMp3 = apex::engine::runMastering (args (viaCli), { 10, nullptr, {} });
    require (limitedMp3.exitCode != 0 && limitedMp3.error.contains ("length limit") && ! viaCli.exists(),
             "MP3 input frame limit failed");
    const auto limitedWav = apex::engine::runMastering ({ one.getFullPathName(), viaCli.getFullPathName() }, { 10, nullptr, {} });
    require (limitedWav.exitCode != 0 && limitedWav.error.contains ("length limit") && ! viaCli.exists(),
             "WAV input frame limit failed");
    // Cancel deterministically at every phase, including after a temporary file
    // has been written but before publication. Never remove existing files.
    const auto baselineCount = dir.findChildFiles (juce::File::findFiles, false).size();
    for (const auto stage : { apex::engine::MasteringPhase::decoding,
                              apex::engine::MasteringPhase::analyzingInput,
                              apex::engine::MasteringPhase::rendering,
                              apex::engine::MasteringPhase::analyzingOutput,
                              apex::engine::MasteringPhase::writing,
                              apex::engine::MasteringPhase::verifying,
                              apex::engine::MasteringPhase::publishing })
    {
        std::atomic<bool> cancel { false };
        bool reached = false;
        apex::engine::MasteringLimits limits { 0, &cancel, [&] (auto current) {
            if (current == stage) { reached = true; cancel.store (true); }
        } };
        const auto cancelled = apex::engine::runMastering (args (viaCli), limits);
        require (reached && cancelled.exitCode == 5 && cancelled.error.contains ("cancelled"), "phase cancellation failed");
        require (! viaCli.exists() && dir.findChildFiles (juce::File::findFiles, false).size() == baselineCount,
                 "cancelled render published or left temporary output");
    }
    std::atomic<bool> preCancelled { true };
    require (apex::engine::runMastering (args (viaCli), { 0, &preCancelled, {} }).exitCode == 5,
             "pre-cancelled request was not rejected");
    const auto unlimitedBySetting = apex::engine::runMastering ({ "--list-presets" }, { 0, nullptr, {} });
    require (unlimitedBySetting.exitCode == 0 && unlimitedBySetting.output.contains ("Transparent"), "preset listing failed");
    const auto invalid = apex::engine::runMastering ({ input.getFullPathName(), viaCli.getFullPathName(), "--target", "nan" });
    require (invalid.exitCode == 2 && invalid.error.contains ("invalid") && ! viaCli.exists(), "invalid input accepted");
    require (input.loadFileAsData (after) && after == before, "source audio changed");

    // The command-line adapter and in-process engine should render byte-identical audio.
    juce::StringArray command { cli.getFullPathName() };
    command.addArray (args (viaCli));
    juce::ChildProcess proc;
    require (proc.start (command), "start CLI");
    const auto output = proc.readAllProcessOutput();
    proc.waitForProcessToFinish (-1);
    if (proc.getExitCode() != 0) std::fprintf (stderr, "%s\n", output.toRawUTF8());
    require (proc.getExitCode() == 0, "CLI render failed");
    juce::MemoryBlock cliAudio;
    require (viaCli.loadFileAsData (cliAudio) && cliAudio == renderedOne, "CLI output differs from in-process output");
    std::puts ("In-process mastering, concurrent isolation, no-overwrite and CLI parity passed");
}
