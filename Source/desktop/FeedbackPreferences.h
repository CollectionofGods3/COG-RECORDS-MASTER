#pragma once
#include "Feedback.h"
#include "FeedbackRevision.h"
#include <array>
#include <cmath>

namespace apex::desktop
{
// Deterministic local preference proposal. This does not train or invoke an AI
// model, infer intent beyond the narrow revision vocabulary, or identify vocals.
// The caller must explicitly use the proposal in a new preview and tell the
// listener what changed. The automatic switch gates this logic; reset removes
// entries through FeedbackStore::clear. No entry is ever executed as a command.
struct FeedbackPreference
{
    FeedbackRevision revision;
    int supportedEntries = 0;
};

inline FeedbackPreference suggestFeedbackPreference (const FeedbackData& data, int preset, int target,
                                                      const juce::var& baselineReport)
{
    FeedbackPreference result;
    if (! data.automatic || preset < 1 || preset > 6 || target < 1 || target > 5)
        return result;

    // Each recognized feedback entry can contribute one vote per dimension.
    // Votes cancel on ties and a majority can apply at most one bounded step,
    // regardless of how many historical entries exist.
    std::array<int, 4> votes {}; // air, bass, compression, loudness
    const auto baselineSettings = baselineReport.getProperty ("settings", {});
    const auto baselineTarget = baselineReport.getProperty ("target", {});
    if (! baselineSettings.isObject() || (! baselineTarget.isDouble() && ! baselineTarget.isInt() && ! baselineTarget.isInt64()))
        return result;
    const std::array<juce::String, 3> names { "airGain", "lowGain", "compRatio" };
    for (const auto& entry : data.entries)
    {
        if (entry.preset != preset || entry.target != target || entry.description.trim().isEmpty()) continue;
        const auto proposal = planFeedbackRevision (entry.description, baselineReport);
        if (! proposal.supported || ! proposal.changed) continue;
        ++result.supportedEntries;
        for (size_t i = 0; i < names.size(); ++i)
        {
            const auto original = baselineSettings.getProperty (juce::Identifier (names[i]), {});
            if (! original.isDouble() && ! original.isInt() && ! original.isInt64()) continue;
            for (const auto& overrideText : proposal.overrides)
                if (overrideText.startsWith (names[i] + "="))
                {
                    const auto delta = overrideText.fromFirstOccurrenceOf ("=", false, false).getDoubleValue() - (double) original;
                    if (delta > 0.00001) ++votes[i];
                    else if (delta < -0.00001) --votes[i];
                    break;
                }
        }
        const auto targetDelta = proposal.target.getDoubleValue() - (double) baselineTarget;
        if (targetDelta > 0.00001) ++votes[3];
        else if (targetDelta < -0.00001) --votes[3];
    }
    juce::StringArray requests;
    const std::array<const char*, 4> positive { "brighter", "more bass", "more compression", "louder" };
    const std::array<const char*, 4> negative { "darker", "less bass", "less compression", "quieter" };
    for (size_t i = 0; i < votes.size(); ++i)
        if (votes[i] != 0) requests.add (votes[i] > 0 ? positive[i] : negative[i]);
    if (! requests.isEmpty())
        result.revision = planFeedbackRevision (requests.joinIntoString (";"), baselineReport);
    return result;
}
} // namespace apex::desktop
