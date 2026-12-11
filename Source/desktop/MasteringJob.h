#pragma once

#include <juce_core/juce_core.h>

namespace apex::desktop
{
struct JobResult
{
    bool started = false;
    juce::uint32 exitCode = 1;
    juce::String output;
};

// Run only on a worker thread. The CLI is responsible for validating audio,
// writing atomically and reporting whether the loudness and peak checks passed.
inline JobResult runMastering (const juce::File& cli, const juce::File& input,
                               const juce::File& output, const juce::String& preset,
                               const juce::String& target)
{
    if (! cli.existsAsFile())
        return { false, 1, "The mastering engine is missing. Keep apex-master-cli next to this app." };

    juce::StringArray args { cli.getFullPathName(), input.getFullPathName(), output.getFullPathName(),
                             "--preset", preset, "--target", target, "--ceiling", "-1", "--bits", "24", "--no-overwrite" };
    juce::ChildProcess process;
    if (! process.start (args))
        return { false, 1, "Could not start the mastering engine." };

    auto log = process.readAllProcessOutput();
    process.waitForProcessToFinish (-1);
    return { true, process.getExitCode(), log };
}
} // namespace apex::desktop
