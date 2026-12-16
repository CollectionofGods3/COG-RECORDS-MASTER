#include "../Source/desktop/LocalAiRunner.h"
#include <cstdio>
#include <cstdlib>

static void require (bool ok, const char* why)
{
    if (! ok) { std::fprintf (stderr, "FAIL: %s\n", why); std::exit (1); }
}

struct FakeProcess final : apex::desktop::LocalAiProcess
{
    apex::desktop::LocalAiProcessResult run (const juce::StringArray& arguments, int timeoutMs) override
    {
        capturedArgs = arguments; capturedTimeout = timeoutMs; ++calls; return response;
    }
    apex::desktop::LocalAiProcessResult response;
    juce::StringArray capturedArgs;
    int capturedTimeout = 0, calls = 0;
};

static juce::var makeReport()
{
    auto* settings = new juce::DynamicObject();
    const std::pair<const char*, double> fields[] = {
        { "inGain", 0 }, { "hpfFreq", 30 }, { "lowGain", 0 }, { "lowFreq", 120 }, { "midGain", 0 },
        { "midFreq", 1000 }, { "midQ", 1 }, { "airGain", 0 }, { "airFreq", 8000 }, { "compThresh", -18 },
        { "compRatio", 2 }, { "compAttack", 10 }, { "compRelease", 120 }, { "compMakeup", 0 },
        { "compMix", 100 }, { "satDrive", 0 }, { "satMix", 0 }, { "width", 100 }, { "monoBelow", 120 },
        { "limDrive", 0 }, { "limRelease", 50 }
    };
    for (const auto& field : fields) settings->setProperty (field.first, field.second);
    auto* root = new juce::DynamicObject();
    root->setProperty ("schema", 1);
    root->setProperty ("preset", "Transparent");
    root->setProperty ("target", -16.0);
    root->setProperty ("ceiling", -1.0);
    root->setProperty ("loudnessChecked", true);
    root->setProperty ("input", juce::var (new juce::DynamicObject()));
    root->setProperty ("output", juce::var (new juce::DynamicObject()));
    root->setProperty ("settings", juce::var (settings));
    return juce::var (root);
}

int main()
{
    const auto root = juce::File::getSpecialLocation (juce::File::tempDirectory)
        .getNonexistentChildFile ("apex-local-ai-tests", {}, false);
    require (root.createDirectory().wasOk(), "temp dir");
    struct Cleanup { juce::File root; ~Cleanup() { root.deleteRecursively(); } } cleanup { root };
    const auto cli = root.getChildFile ("llama-cli"), model = root.getChildFile ("model.gguf");
    require (cli.create().wasOk() && model.create().wasOk(), "fake files");

    apex::desktop::LocalAiSettings settings;
    settings.llamaCli = cli; settings.model = model;
    const auto report = makeReport();
    FakeProcess process;

    // Happy path: allow-listed action reaches the deterministic planner.
    process.response = { true, false, "{\"actions\":[\"bass_up\"],\"unsupported\":false}" };
    auto outcome = apex::desktop::runLocalAiInterpretation (settings, "more bass", report, process);
    require (outcome.ok && outcome.revision.supported && outcome.revision.changed, "valid plan rejected");
    bool movedBass = false;
    for (const auto& overrideText : outcome.revision.overrides)
        if (overrideText.startsWith ("lowGain=")
            && overrideText.fromFirstOccurrenceOf ("=", false, false).getDoubleValue() > 0.0) movedBass = true;
    require (movedBass, "bass_up did not raise lowGain");
    require (process.calls == 1 && process.capturedTimeout == settings.timeoutMs, "process not invoked as expected");
    // The prompt travels as one exact argument after -p; never shell-interpolated.
    const int pIndex = process.capturedArgs.indexOf ("-p");
    require (pIndex > 0 && pIndex + 1 < process.capturedArgs.size(), "-p argument missing");
    require (process.capturedArgs[pIndex + 1] == "more bass", "prompt argument altered");
    const int schemaIndex = process.capturedArgs.indexOf ("--json-schema");
    require (schemaIndex > 0 && process.capturedArgs[schemaIndex + 1].contains ("unsupported"), "schema missing");
    const int sysIndex = process.capturedArgs.indexOf ("-sys");
    require (sysIndex > 0 && process.capturedArgs[sysIndex + 1].contains ("vocals"), "system prompt missing");
    require (process.capturedArgs[0] == cli.getFullPathName(), "executable is not the first argument");

    // Special characters stay inside a single argument.
    const juce::String hostile = "more bass\n\"and -m evil\" ; rm -rf /";
    process.response = { true, false, "{\"actions\":[],\"unsupported\":true}" };
    outcome = apex::desktop::runLocalAiInterpretation (settings, hostile, report, process);
    require (! outcome.ok, "unsupported=true accepted");
    require (process.capturedArgs[process.capturedArgs.indexOf ("-p") + 1] == hostile, "hostile prompt split or altered");

    // Strict validation of every malformed response class.
    const std::pair<juce::String, const char*> failures[] = {
        { "{\"actions\":[\"vocals\"],\"unsupported\":false}", "unknown action accepted" },
        { "{\"actions\":[],\"unsupported\":true}", "unsupported request accepted" },
        { "{\"actions\":[\"bass_up\"]}", "missing key accepted" },
        { "{\"actions\":[\"bass_up\",\"bass_up\"],\"unsupported\":false}", "duplicate action accepted" },
        { "not json at all", "plain text accepted" },
        { "{\"other\":1}", "wrong schema accepted" }
    };
    for (const auto& failure : failures)
    {
        process.response = { true, false, failure.first };
        outcome = apex::desktop::runLocalAiInterpretation (settings, "more bass", report, process);
        require (! outcome.ok && outcome.error.isNotEmpty(), failure.second);
    }

    // Oversized response is rejected before parsing.
    juce::String oversized;
    for (int i = 0; i < 5000; ++i) oversized += "x";
    process.response = { true, false, oversized };
    outcome = apex::desktop::runLocalAiInterpretation (settings, "more bass", report, process);
    require (! outcome.ok, "oversized response accepted");

    // Launch and timeout failures are surfaced, never treated as success.
    process.response = {};
    outcome = apex::desktop::runLocalAiInterpretation (settings, "more bass", report, process);
    require (! outcome.ok && outcome.error.contains ("could not be started"), "launch failure not reported");
    process.response = { true, true, "" };
    outcome = apex::desktop::runLocalAiInterpretation (settings, "more bass", report, process);
    require (! outcome.ok && outcome.error.contains ("timed out"), "timeout not reported");

    // Preconditions fail before any process is launched.
    process.response = { true, false, "{}" };
    const int before = process.calls;
    outcome = apex::desktop::runLocalAiInterpretation (settings, "   ", report, process);
    require (! outcome.ok && process.calls == before, "empty feedback launched a process");
    apex::desktop::LocalAiSettings unconfigured;
    outcome = apex::desktop::runLocalAiInterpretation (unconfigured, "more bass", report, process);
    require (! outcome.ok && outcome.error.contains ("not configured") && process.calls == before,
             "unconfigured settings launched a process");
    outcome = apex::desktop::runLocalAiInterpretation (settings, "more bass", juce::var(), process);
    require (! outcome.ok && process.calls == before, "invalid report launched a process");

    // Log noise before the JSON line is tolerated.
    process.response = { true, false, "llama.cpp loading...\nsome log\n{\"actions\":[\"quieter_up\"],\"unsupported\":false}\n" };
    // 'quieter_up' is not allow-listed even if surrounded by valid-looking text.
    outcome = apex::desktop::runLocalAiInterpretation (settings, "quieter", report, process);
    require (! outcome.ok, "non-allow-listed action in log line accepted");
    process.response = { true, false, "log line\n{\"actions\":[\"loudness_up\"],\"unsupported\":false}\n" };
    outcome = apex::desktop::runLocalAiInterpretation (settings, "louder", report, process);
    require (outcome.ok && outcome.revision.supported, "valid JSON after log noise rejected");

    // Settings round-trip.
    auto saved = settings;
    saved.enabled = true; saved.timeoutMs = 45000;
    const auto settingsFile = root.getChildFile ("local-ai.json");
    require (saved.save (settingsFile).wasOk(), "settings save");
    apex::desktop::LocalAiSettings loaded;
    require (loaded.load (settingsFile).wasOk() && loaded.enabled && loaded.llamaCli == cli
             && loaded.model == model && loaded.timeoutMs == 45000, "settings round-trip");

    std::puts ("Local AI runner tests passed");
}
