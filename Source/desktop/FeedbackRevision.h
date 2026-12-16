#pragma once
#include <juce_core/juce_core.h>
#include <array>
#include <cmath>

namespace apex::desktop
{
// Intentionally narrow, deterministic fallback. This is not an AI model and
// does not identify instruments, diagnose a mix, or correct vocal pitch.
struct FeedbackRevision
{
    bool supported = false, changed = false;
    juce::String message, target;
    juce::StringArray overrides;
};

inline FeedbackRevision planFeedbackRevision (const juce::String& text, const juce::var& report)
{
    FeedbackRevision result;
    if (! report.isObject() || ! report.getProperty ("settings", {}).isObject())
    { result.message = "The last preview has no usable settings; create a new preview first."; return result; }
    auto normalized = text.toLowerCase().trim();
    normalized = normalized.replaceCharacter ('\n', ';').replaceCharacter (',', ';')
                           .replaceCharacter ('.', ';').replaceCharacter ('!', ';').replaceCharacter ('?', ';');
    normalized = normalized.replace (" and ", ";").replace (" but ", ";");
    juce::StringArray parts;
    parts.addTokens (normalized, ";", "");
    parts.trim(); parts.removeEmptyStrings();
    if (parts.isEmpty()) { result.message = "Write a request before asking for a revision."; return result; }
    enum { brightness, bass, compression, loudness, count };
    std::array<int, count> directions {};
    for (auto part : parts)
    {
        part = part.trim();
        // Strip only polite leading phrases, never negations or instrument names.
        for (int i = 0; i < 3; ++i)
        {
            bool removed = false;
            for (const char* prefix : { "please ", "i want ", "i would like ", "make it ", "make the mix ", "the mix is ", "it is ", "it's ", "slightly ", "a little " })
                if (part.startsWith (prefix)) { part = part.substring ((int) std::char_traits<char>::length (prefix)).trim(); removed = true; break; }
            if (! removed) break;
        }
        int kind = -1, direction = 0;
        const auto match = [&] (std::initializer_list<const char*> choices) {
            for (auto choice : choices) if (part == choice) return true;
            return false;
        };
        if (match ({ "brighter", "more bright", "more brightness", "too dark" })) { kind = brightness; direction = 1; }
        else if (match ({ "darker", "less bright", "less brightness", "too bright", "less harsh" })) { kind = brightness; direction = -1; }
        else if (match ({ "more bass", "bassier", "more low end", "too thin" })) { kind = bass; direction = 1; }
        else if (match ({ "less bass", "less low end", "too much bass", "too bassy" })) { kind = bass; direction = -1; }
        else if (match ({ "more compression", "more compressed" })) { kind = compression; direction = 1; }
        else if (match ({ "less compression", "less compressed", "too compressed", "more dynamic" })) { kind = compression; direction = -1; }
        else if (match ({ "louder", "more loudness", "too quiet" })) { kind = loudness; direction = 1; }
        else if (match ({ "quieter", "less loudness", "too loud" })) { kind = loudness; direction = -1; }
        if (kind < 0)
        {
            result.message = "Not understood: '" + part + "'. No audio changes were made. "
                             "Try 'more bass', 'less bright', 'louder', or 'less compression'. "
                             "This version cannot tune or isolate vocals or ad-libs.";
            return result;
        }
        if (directions[(size_t) kind] != 0)
        { result.message = "The request repeats or conflicts on one setting. Please clarify; no changes were made."; return result; }
        directions[(size_t) kind] = direction;
    }
    const auto settings = report.getProperty ("settings", {});
    struct Setting { const char* key; double minimum, maximum; };
    static constexpr Setting fields[] = {
        { "inGain", -24, 24 }, { "hpfFreq", 10, 120 }, { "lowGain", -12, 12 }, { "lowFreq", 30, 400 },
        { "midGain", -12, 12 }, { "midFreq", 200, 8000 }, { "midQ", .3, 4 }, { "airGain", -12, 12 },
        { "airFreq", 2000, 16000 }, { "compThresh", -40, 0 }, { "compRatio", 1, 10 },
        { "compAttack", .1, 100 }, { "compRelease", 10, 1000 }, { "compMakeup", 0, 18 },
        { "compMix", 0, 100 }, { "satDrive", 0, 100 }, { "satMix", 0, 100 }, { "width", 0, 200 },
        { "monoBelow", 0, 300 }, { "limDrive", -24, 30 }, { "limRelease", 1, 1000 }
    };
    juce::StringArray changes;
    for (const auto& f : fields)
    {
        const auto value = settings.getProperty (f.key, {});
        if ((! value.isDouble() && ! value.isInt() && ! value.isInt64()) || ! std::isfinite ((double) value)
            || (double) value < f.minimum || (double) value > f.maximum)
        { result.message = "The preview settings are incomplete or invalid; no changes were made."; return result; }
        const double oldValue = (double) value;
        double next = oldValue;
        const juce::String key (f.key);
        if (key == "airGain") next = juce::jlimit (f.minimum, f.maximum, oldValue + .8 * directions[brightness]);
        else if (key == "lowGain") next = juce::jlimit (f.minimum, f.maximum, oldValue + .8 * directions[bass]);
        else if (key == "compRatio") next = juce::jlimit (f.minimum, f.maximum, oldValue + .25 * directions[compression]);
        if (std::abs (next - oldValue) > .00001)
            changes.add (key + ": " + juce::String (oldValue, 2) + " -> " + juce::String (next, 2));
        result.overrides.add (key + "=" + juce::String (next, 6));
    }
    const auto target = report.getProperty ("target", {});
    if ((! target.isDouble() && ! target.isInt() && ! target.isInt64()) || ! std::isfinite ((double) target)
        || (double) target < -70 || (double) target > 0)
    { result.message = "The preview target is invalid; no changes were made."; result.overrides.clear(); return result; }
    const double oldTarget = (double) target;
    const double nextTarget = juce::jlimit (-70.0, 0.0, oldTarget + directions[loudness]);
    if (nextTarget != oldTarget) changes.add ("Loudness target: " + juce::String (oldTarget, 1) + " -> " + juce::String (nextTarget, 1) + " LUFS");
    result.target = juce::String (nextTarget, 2);
    result.supported = true;
    result.changed = ! changes.isEmpty();
    result.message = result.changed ? "Feedback revision (whole mix, not individual vocals):\n- " + changes.joinIntoString ("\n- ")
                                    : "No change was possible: the requested setting is already at its limit.";
    return result;
}
} // namespace apex::desktop
