#pragma once

#include <juce_core/juce_core.h>

namespace apex::desktop
{
struct JobResult
{
    bool started = false;
    juce::uint32 exitCode = 1;
    juce::String output;
    juce::var report;
};

// Run only on a worker thread. The CLI is responsible for validating audio,
// writing atomically and reporting whether the loudness and peak checks passed.
inline JobResult runMastering (const juce::File& cli, const juce::File& input,
                               const juce::File& output, const juce::String& preset,
                               const juce::String& target, const juce::StringArray& overrides = {})
{
    if (! cli.existsAsFile())
        return { false, 1, "The mastering engine is missing. Keep apex-master-cli next to this app.", {} };

    juce::StringArray args { cli.getFullPathName(), input.getFullPathName(), output.getFullPathName(),
                             "--preset", preset, "--target", target, "--ceiling", "-1", "--bits", "24", "--no-overwrite", "--machine-report" };
    for (const auto& setting : overrides) { args.add ("--set"); args.add (setting); }
    juce::ChildProcess process;
    if (! process.start (args))
        return { false, 1, "Could not start the mastering engine.", {} };

    auto log = process.readAllProcessOutput();
    process.waitForProcessToFinish (-1);
    juce::var report;
    auto lines = juce::StringArray::fromLines (log);
    // Only accept a report on the final non-empty line. Input filenames may
    // contain newlines and must never be interpreted as a report.
    for (int i = lines.size(); --i >= 0;)
    {
        if (lines[i].trim().isEmpty()) continue;
        constexpr auto prefix = "APEX_MACHINE_REPORT:";
        if (lines[i].startsWith (prefix))
        {
            juce::JSON::parse (lines[i].substring ((int) std::char_traits<char>::length (prefix)), report);
            lines.remove (i);
        }
        break;
    }
    return { true, process.getExitCode(), lines.joinIntoString ("\n"), report };
}
} // namespace apex::desktop
