#pragma once
#include "MasteringJob.h"
#include "MasteringReport.h"
#include "FeedbackPreferences.h"

namespace apex::desktop
{
struct PersonalizedJobResult
{
    JobResult mastering;
    juce::File preview;
    juce::String preferenceNotice;
    bool preferenceApplied = false;
};

inline bool isUsablePreview (const JobResult& result, const juce::File& file)
{
    return result.started && (result.exitCode == 0 || result.exitCode == 3 || result.exitCode == 4)
        && validReport (result.report) && file.existsAsFile();
}

// Worker-thread helper: render the requested baseline first, then, if enabled,
// render at most one bounded locally remembered revision from the original input.
// Keep the baseline if the second job fails. Neither path is a final export.
inline PersonalizedJobResult runPersonalizedMastering (const juce::File& cli, const juce::File& input,
                                                       const juce::File& baseline, const juce::File& adjusted,
                                                       const juce::String& preset, const juce::String& target,
                                                       const juce::StringArray& overrides,
                                                       const FeedbackData& feedback, int presetId, int targetId,
                                                       bool useWrittenPreferences)
{
    PersonalizedJobResult result;
    result.preview = baseline;
    result.mastering = runMastering (cli, input, baseline, preset, target, overrides);
    if (! useWrittenPreferences || ! isUsablePreview (result.mastering, baseline)) return result;
    const auto suggestion = suggestFeedbackPreference (feedback, presetId, targetId, result.mastering.report);
    if (! suggestion.revision.supported || ! suggestion.revision.changed) return result;
    // Do not delete anything at an already-existing adjusted path, even on failure.
    if (adjusted == baseline || adjusted == input || adjusted.exists())
    {
        result.preferenceNotice = "Saved written preferences could not be applied safely; the unchanged baseline is available.";
        return result;
    }
    auto revised = runMastering (cli, input, adjusted, preset, suggestion.revision.target, suggestion.revision.overrides);
    if (! isUsablePreview (revised, adjusted))
    {
        // CLI no-overwrite may have lost a race to another creator; do not delete
        // adjusted here because ownership is not established on a failed job.
        result.preferenceNotice = "Saved written preferences could not be applied; the unchanged baseline is available.";
        return result;
    }
    result.preferenceNotice = "Applied your saved written preferences (deterministic whole-mix settings, not AI):\n"
                              + suggestion.revision.message;
    result.preferenceApplied = true;
    result.mastering = std::move (revised);
    result.preview = adjusted;
    baseline.deleteFile(); // both files live in the app-owned temporary directory
    return result;
}
} // namespace apex::desktop
