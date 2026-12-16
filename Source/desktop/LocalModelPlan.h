#pragma once
#include "FeedbackRevision.h"

namespace apex::desktop
{
// Experimental validation boundary for a future offline language model.
// This does not load or run a model. Never treat model output as a command,
// filename, plugin, shell fragment, or proof of what was heard in the audio.
inline FeedbackRevision validateLocalModelPlan (const juce::String& response, const juce::var& report)
{
    FeedbackRevision rejected;
    rejected.message = "Local AI response was invalid or unsupported; no audio changes were made.";
    if (response.getNumBytesAsUTF8() > 4096) return rejected;
    juce::var root;
    if (juce::JSON::parse (response, root).failed() || ! root.isObject()) return rejected;
    const auto* obj = root.getDynamicObject();
    if (obj == nullptr || obj->getProperties().size() != 2 || ! obj->hasProperty ("actions")
        || ! obj->hasProperty ("unsupported")) return rejected;
    const auto unsupported = root.getProperty ("unsupported", {});
    if (! unsupported.isBool() || (bool) unsupported) return rejected;
    const auto actions = root.getProperty ("actions", {});
    if (! actions.isArray()) return rejected;
    const auto* list = actions.getArray();
    if (list == nullptr || list->isEmpty() || list->size() > 4) return rejected;
    juce::StringArray phrases;
    for (const auto& action : *list)
    {
        if (! action.isString()) return rejected;
        const auto name = action.toString();
        if      (name == "brightness_up")   phrases.add ("brighter");
        else if (name == "brightness_down") phrases.add ("less bright");
        else if (name == "bass_up")         phrases.add ("more bass");
        else if (name == "bass_down")       phrases.add ("less bass");
        else if (name == "compression_up")  phrases.add ("more compression");
        else if (name == "compression_down") phrases.add ("less compression");
        else if (name == "loudness_up")     phrases.add ("louder");
        else if (name == "loudness_down")   phrases.add ("quieter");
        else return rejected;
    }
    return planFeedbackRevision (phrases.joinIntoString (";"), report);
}
} // namespace apex::desktop
