#pragma once
// Optional local llama.cpp interpretation of written feedback. The model never
// executes anything: its JSON goes through the same strict validator as the
// research probe, and only allow-listed revision phrases can reach the planner.
// The subprocess is launched with an argument array (never a shell string).
#include <juce_core/juce_core.h>
#include "FeedbackRevision.h"
#include "LocalModelPlan.h"
#include "MasteringReport.h"
#include <memory>

namespace apex::desktop
{
inline const char* localAiSystemPrompt()
{
    return "Map feedback about a music mix into JSON actions. If a request involves "
           "vocals, ad libs, tuning, conflicting or unknown changes set unsupported true "
           "and actions empty. Otherwise use the action matching the feedback. "
           "Allowed actions are bass_up, bass_down, brightness_up, brightness_down, "
           "loudness_up, loudness_down, compression_up, compression_down.";
}

inline juce::String localAiJsonSchema()
{
    return "{\"type\":\"object\",\"properties\":{\"actions\":{\"type\":\"array\",\"items\":"
           "{\"type\":\"string\",\"enum\":[\"bass_up\",\"bass_down\",\"brightness_up\","
           "\"brightness_down\",\"loudness_up\",\"loudness_down\",\"compression_up\","
           "\"compression_down\"]},\"maxItems\":4},\"unsupported\":{\"type\":\"boolean\"}},"
           "\"required\":[\"actions\",\"unsupported\"],\"additionalProperties\":false}";
}

struct LocalAiSettings
{
    bool enabled = false;
    juce::File llamaCli, model;
    int timeoutMs = 120000;

    static juce::File defaultFile()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
            .getChildFile ("ApexMaster").getChildFile ("local-ai.json");
    }

    bool configured() const { return llamaCli.existsAsFile() && model.existsAsFile(); }

    // The file defaults to the app settings location; tests pass a temp path.
    juce::Result load (const juce::File& file = defaultFile())
    {
        if (! file.existsAsFile()) return juce::Result::ok();
        juce::var root;
        const auto parsed = juce::JSON::parse (file.loadFileAsString(), root);
        if (parsed.failed() || ! root.isObject())
            return juce::Result::fail ("Local AI settings were unreadable; choose the files again.");
        enabled = (bool) root.getProperty ("enabled", false);
        llamaCli = juce::File (root.getProperty ("llamaCli", "").toString());
        model = juce::File (root.getProperty ("model", "").toString());
        timeoutMs = juce::jlimit (5000, 600000, (int) root.getProperty ("timeoutMs", 120000));
        return juce::Result::ok();
    }

    juce::Result save (const juce::File& file = defaultFile()) const
    {
        if (! file.getParentDirectory().createDirectory().wasOk())
            return juce::Result::fail ("Could not create the settings folder.");
        juce::DynamicObject::Ptr root (new juce::DynamicObject());
        root->setProperty ("enabled", enabled);
        root->setProperty ("llamaCli", llamaCli.getFullPathName());
        root->setProperty ("model", model.getFullPathName());
        root->setProperty ("timeoutMs", timeoutMs);
        // Not crash-atomic; a torn file is rejected by load() with instructions.
        if (! file.replaceWithText (juce::JSON::toString (juce::var (root), true)))
            return juce::Result::fail ("Could not save local AI settings.");
        return juce::Result::ok();
    }
};

struct LocalAiProcessResult { bool launched = false, timedOut = false; juce::String output; };

// Abstracted so tests never need a real model binary.
struct LocalAiProcess
{
    virtual ~LocalAiProcess() = default;
    virtual LocalAiProcessResult run (const juce::StringArray& arguments, int timeoutMs) = 0;
};

class ChildProcessLocalAi final : public LocalAiProcess
{
public:
    LocalAiProcessResult run (const juce::StringArray& arguments, int timeoutMs) override
    {
        LocalAiProcessResult result;
        if (arguments.isEmpty() || timeoutMs <= 0) return result;
        if (! process.start (arguments, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr))
            return result;
        result.launched = true;
        // If the child ever fills its output pipe it stops progressing; the
        // timeout kills it instead of hanging the app.
        if (! process.waitForProcessToFinish (timeoutMs))
        {
            process.kill();
            result.timedOut = true;
            return result;
        }
        result.output = process.readAllProcessOutput();
        return result;
    }
private:
    juce::ChildProcess process;
};

inline juce::StringArray buildLocalAiArguments (const LocalAiSettings& settings, const juce::String& feedback)
{
    juce::StringArray args;
    args.add (settings.llamaCli.getFullPathName());
    args.add ("-m");            args.add (settings.model.getFullPathName());
    args.add ("-c");            args.add ("1024");
    args.add ("-t");            args.add ("2");
    args.add ("-n");            args.add ("160");
    args.add ("--temp");        args.add ("0");
    args.add ("--single-turn");
    args.add ("--no-display-prompt");
    args.add ("--simple-io");
    args.add ("--no-show-timings");
    args.add ("--log-disable");
    args.add ("--json-schema"); args.add (localAiJsonSchema());
    args.add ("-sys");          args.add (localAiSystemPrompt());
    args.add ("-p");            args.add (feedback);
    return args;
}

struct LocalAiOutcome
{
    bool ok = false;
    FeedbackRevision revision;
    juce::String error;
};

inline LocalAiOutcome runLocalAiInterpretation (const LocalAiSettings& settings, const juce::String& feedback,
                                                const juce::var& report, LocalAiProcess& process)
{
    LocalAiOutcome outcome;
    const auto text = feedback.trim();
    if (text.isEmpty()) { outcome.error = "Write feedback before asking the local AI."; return outcome; }
    if (text.getNumBytesAsUTF8() > 4000) { outcome.error = "The feedback is too long for the local AI."; return outcome; }
    if (! settings.configured())
    {
        outcome.error = "Local AI is not configured. Choose a llama.cpp llama-cli executable and a GGUF model file.";
        return outcome;
    }
    if (! validReport (report))
    {
        outcome.error = "The last preview has no usable report; create a new preview first.";
        return outcome;
    }
    const auto result = process.run (buildLocalAiArguments (settings, text), settings.timeoutMs);
    if (result.timedOut)
    {
        outcome.error = "The local AI timed out and was stopped; no audio changes were made.";
        return outcome;
    }
    if (! result.launched)
    {
        outcome.error = "The local AI executable could not be started; no audio changes were made.";
        return outcome;
    }
    juce::String candidate;
    for (const auto& line : juce::StringArray::fromLines (result.output))
        if (line.trim().startsWith ("{")) candidate = line.trim();
    if (candidate.isEmpty())
    {
        outcome.error = "The local AI returned no JSON; no audio changes were made.";
        return outcome;
    }
    outcome.revision = validateLocalModelPlan (candidate, report);
    if (! outcome.revision.supported)
    {
        outcome.error = outcome.revision.message.isNotEmpty()
            ? outcome.revision.message
            : "The local AI response was invalid or unsupported; no audio changes were made.";
        return outcome;
    }
    outcome.ok = true;
    return outcome;
}
} // namespace apex::desktop
