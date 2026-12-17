#include "../Source/mobile/PreviewSession.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

static void require (bool condition, const char* message)
{
    if (! condition) { std::fprintf (stderr, "FAIL: %s\n", message); std::exit (1); }
}

int main (int argc, char** argv)
{
    require (argc == 2, "expected MP3 fixture");
    const juce::File source (juce::String::fromUTF8 (argv[1]));
    const auto root = juce::File::getSpecialLocation (juce::File::tempDirectory)
                          .getNonexistentChildFile ("apex-mobile-session-test", {}, false);
    require (root.createDirectory().wasOk(), "create cache root");
    struct Cleanup { juce::File dir; ~Cleanup() { dir.deleteRecursively(); } } cleanup { root };
    juce::MemoryBlock before, after;
    require (source.loadFileAsData (before), "read source fixture");
    juce::File preview, folder;
    {
        apex::mobile::PreviewSession session;
        require (session.create (root).wasOk(), "create session");
        require (session.render ("Transparent", -14, 100).status.failed(), "render without source");
        auto stream = source.createInputStream();
        require (stream != nullptr && session.import (*stream, "chosen.mp3", 5 * 1024 * 1024).wasOk(), "import source");
        auto blocked = session.render ("Transparent", -14, 10);
        require (blocked.status.failed() && blocked.file == juce::File(), "frame limit must fail closed");
        require (session.render ("Transparent", -14, 0).status.wasOk(), "zero limit must mean unlimited");
        require (session.render ("nonexistent preset", -14, 5000000).status.failed(), "invalid preset accepted");
        std::atomic<bool> cancel { false };
        auto cancelled = session.render ("Transparent", -14, 5000000, &cancel, [&] (auto phase) {
            if (phase == apex::engine::MasteringPhase::verifying) cancel.store (true);
        });
        require (cancelled.status.failed() && cancelled.mastering.exitCode == 5 && cancelled.file == juce::File(),
                 "cancelled preview published");
        auto result = session.render ("Transparent", -14, 5000000);
        if (result.status.failed()) std::fprintf (stderr, "%s\n", result.status.getErrorMessage().toRawUTF8());
        require (result.status.wasOk() && result.file.existsAsFile(), "preview failed");
        require (result.mastering.report.isObject() && result.mastering.report.getProperty ("preset", {}).toString() == "Transparent", "preview report");
        preview = result.file; folder = preview.getParentDirectory();
        require (folder.getParentDirectory() == root, "preview not inside private cache");
        require (root.findChildFiles (juce::File::findFiles, false).isEmpty(), "created final output");
        // A text revision is rendered into a new private file; preserve the
        // baseline on either success or a rejected override.
        juce::StringArray overrides { "lowGain=0.800000" };
        auto revised = session.render ("Transparent", -14, 5000000, nullptr, {}, overrides);
        require (revised.status.wasOk() && revised.file != preview && preview.existsAsFile(), "revision must preserve baseline");
        const auto settings = revised.mastering.report.getProperty ("settings", {});
        require (std::abs ((double) settings.getProperty ("lowGain", 0) - 0.8) < 0.01, "revision override missing");
        juce::MemoryBlock baselineBytes, revisionBytes;
        require (preview.loadFileAsData (baselineBytes) && revised.file.loadFileAsData (revisionBytes)
                 && baselineBytes != revisionBytes, "revision did not change audio");
        auto invalidOverride = session.render ("Transparent", -14, 5000000, nullptr, {}, { "not-a-setting=1" });
        require (invalidOverride.status.failed() && invalidOverride.file == juce::File() && preview.existsAsFile(),
                 "bad override must fail without discarding baseline");
        auto second = session.render ("Warm", -14, 5000000);
        require (second.status.wasOk() && second.file != preview && preview.existsAsFile(), "independent second preview");
        // Optional vocal treatment runs inside render and always reports what it
        // did (applied or not); a disabled config must add no report state.
        apex::treatment::TreatmentConfig treatment;
        treatment.enabled = true;
        auto treated = session.render ("Transparent", -14, 5000000, nullptr, {}, {}, &treatment);
        require (treated.status.wasOk() && treated.file.existsAsFile(), "treated preview failed");
        require (treated.mastering.report.isObject(), "treated report missing");
        const auto treatmentState = treated.mastering.report.getProperty ("vocalTreatment", {});
        require (treatmentState.isObject() && treatmentState.getProperty ("message", "").toString().isNotEmpty(),
                 "treatment state missing");
        apex::treatment::TreatmentConfig off;
        auto untreated = session.render ("Transparent", -14, 5000000, nullptr, {}, {}, &off);
        require (untreated.status.wasOk() && untreated.file.existsAsFile(), "untreated preview failed");
        require (! untreated.mastering.report.hasProperty ("vocalTreatment"), "disabled treatment left state");
        auto failingSelection = source.createInputStream();
        require (failingSelection != nullptr && session.import (*failingSelection, "bad.exe", 1024).failed(), "bad import accepted");
        require (session.render ("Transparent", -14, 5000000).status.failed(), "stale source reused after failed import");
        require (source.loadFileAsData (after) && after == before, "source changed");
    }
    require (! folder.exists() && ! preview.exists(), "session cleanup");
    std::puts ("Mobile private import and preview workflow tests passed");
}
