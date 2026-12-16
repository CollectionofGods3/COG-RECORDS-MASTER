#include "../Source/desktop/MasteringJob.h"
#include "../Source/desktop/MasteringReport.h"
#include "../Source/desktop/Feedback.h"
#include "../Source/desktop/FeedbackRevision.h"
#include "../Source/desktop/FeedbackPreferences.h"
#include "../Source/desktop/PersonalizedJob.h"
#include "../Source/desktop/LocalModelPlan.h"
#include "../Source/desktop/PreviewFiles.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

static void require (bool ok, const char* message)
{
    if (! ok) { std::fprintf (stderr, "FAIL: %s\n", message); std::exit (1); }
}

int main (int argc, char** argv)
{
    require (argc == 3, "expected CLI path and MP3 fixture");
    const juce::File cli (juce::String::fromUTF8 (argv[1]));
    require (cli.existsAsFile(), "CLI missing");
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                         .getNonexistentChildFile ("Apex desktop test", {}, false);
    require (dir.createDirectory().wasOk(), "create temporary directory");
    struct Cleanup { juce::File dir; ~Cleanup() { dir.deleteRecursively(); } } cleanup { dir };
    const auto input = dir.getChildFile ("input song & mix.wav");
    const auto output = dir.getChildFile ("my mastered song.wav");

    // One second of little-endian 16-bit mono WAV at 48 kHz.
    {
        auto stream = input.createOutputStream();
        require (stream != nullptr && ! stream->failedToOpen(), "open fixture");
        constexpr int samples = 48000;
        stream->write ("RIFF", 4); stream->writeInt (36 + samples * 2); stream->write ("WAVEfmt ", 8);
        stream->writeInt (16); stream->writeShort (1); stream->writeShort (1); stream->writeInt (48000);
        stream->writeInt (96000); stream->writeShort (2); stream->writeShort (16);
        stream->write ("data", 4); stream->writeInt (samples * 2);
        for (int i = 0; i < samples; ++i)
            stream->writeShort ((short) (std::sin (2 * 3.141592653589793 * 440 * i / 48000) * 5000));
        stream->flush();
        require (stream->getStatus().wasOk(), "write fixture");
    }

    auto missing = apex::desktop::runMastering (dir.getChildFile ("missing-engine"), input, output, "Transparent", "-14");
    require (! missing.started, "missing engine must be reported");

    require (output.replaceWithText ("do not replace"), "create sentinel");
    auto blocked = apex::desktop::runMastering (cli, input, output, "Transparent", "-14");
    require (blocked.started && blocked.exitCode != 0, "existing output must be rejected");
    require (output.loadFileAsString() == "do not replace", "existing output changed");
    require (output.deleteFile(), "delete sentinel");

    auto success = apex::desktop::runMastering (cli, input, output, "Transparent", "-14");
    if (! success.started || success.exitCode != 0)
        std::fprintf (stderr, "%s\n", success.output.toRawUTF8());
    require (success.started && success.exitCode == 0 && output.existsAsFile(), "mastering job failed");
    require (success.output.contains ("Distribution check"), "report missing");
    require (apex::desktop::validReport (success.report), "structured report missing");
    require (success.report.getProperty ("preset", "").toString() == "Transparent", "wrong preset in report");
    require ((int) success.report.getProperty ("bits", 0) == 24, "wrong bit depth in report");
    require (! success.output.contains ("APEX_MACHINE_REPORT:"), "machine data leaked into log");
    // Feedback revisions are bounded whole-mix settings, not vocal tuning or AI.
    const auto revision = apex::desktop::planFeedbackRevision ("Please make it brighter and more bass", success.report);
    require (revision.supported && revision.changed && revision.message.contains ("whole mix"), "supported feedback not interpreted");
    require (revision.overrides.contains ("airGain=0.800000") && revision.overrides.contains ("lowGain=0.800000"), "incorrect feedback settings");
    for (const auto* text : { "tune the vocals", "do not make it brighter", "more bass and tune the adlibs", "brighter and darker", "make the vocals brighter", "improve this song" })
    {
        const auto rejected = apex::desktop::planFeedbackRevision (text, success.report);
        require (! rejected.supported && ! rejected.changed, "ambiguous or unsupported feedback accepted");
    }
    // Prototype validation for a future model: reject arbitrary or unsafe output.
    const auto modelPlan = apex::desktop::validateLocalModelPlan (R"({"actions":["bass_up","brightness_down"],"unsupported":false})", success.report);
    require (modelPlan.supported && modelPlan.overrides.contains ("lowGain=0.800000")
             && modelPlan.overrides.contains ("airGain=-0.800000"), "valid structured feedback plan rejected");
    for (const auto* response : {
        R"({"actions":["tune_vocals"],"unsupported":false})", R"({"actions":["bass_up"],"unsupported":true})",
        R"({"actions":["bass_up"],"unsupported":false,"command":"run"})", R"({"actions":["bass_up;rm"],"unsupported":false})",
        R"({"actions":["bass_up","bass_down"],"unsupported":false})", R"({"actions":[1],"unsupported":false})",
        R"({"actions":[],"unsupported":false})", "not JSON" })
        require (! apex::desktop::validateLocalModelPlan (response, success.report).supported, "unsafe model plan accepted");
    const auto revisedFile = dir.getChildFile ("revised.wav");
    const auto revised = apex::desktop::runMastering (cli, input, revisedFile, "Transparent", revision.target, revision.overrides);
    if (! revised.started || revised.exitCode != 0) std::fprintf (stderr, "%s\n", revised.output.toRawUTF8());
    require (revised.started && revised.exitCode == 0 && revisedFile.existsAsFile(), "feedback revision job failed");
    const auto revisedSettings = revised.report.getProperty ("settings", {});
    require (std::abs ((double) revisedSettings.getProperty ("airGain", 0) - 0.8) < 0.01, "revision air setting missing");
    require (std::abs ((double) revisedSettings.getProperty ("lowGain", 0) - 0.8) < 0.01, "revision bass setting missing");
    juce::MemoryBlock originalAudio, revisedAudio;
    require (output.loadFileAsData (originalAudio) && revisedFile.loadFileAsData (revisedAudio)
             && originalAudio != revisedAudio, "feedback did not change output audio");
    const auto roundTwo = apex::desktop::planFeedbackRevision ("more bass", revised.report);
    require (roundTwo.supported && roundTwo.overrides.contains ("lowGain=1.600000"), "revision did not preserve previous settings");
    // Historical written requests can suggest one bounded whole-mix step. The
    // automatic switch and reset must leave no proposal, and unrelated presets
    // and unsupported/vocal requests must never influence the result.
    apex::desktop::FeedbackData history;
    history.entries.add ({ 1, 1, 0, 1, "more bass", false });
    history.entries.add ({ 1, 1, 0, 1, "more bass", false });
    history.entries.add ({ 1, 1, 0, 1, "less bass", false });
    history.entries.add ({ 2, 1, 0, 1, "less bright", false });
    history.entries.add ({ 1, 1, 0, 1, "tune the vocals", false });
    const auto learned = apex::desktop::suggestFeedbackPreference (history, 1, 1, success.report);
    require (learned.supportedEntries == 3 && learned.revision.supported && learned.revision.changed
             && learned.revision.overrides.contains ("lowGain=0.800000"), "written preference proposal");
    const auto baselinePath = dir.getChildFile ("automatic-baseline.wav");
    const auto adjustedPath = dir.getChildFile ("automatic-adjusted.wav");
    const auto automatic = apex::desktop::runPersonalizedMastering (cli, input, baselinePath, adjustedPath,
                                        "Transparent", "-14", {}, history, 1, 1, true);
    require (automatic.preferenceApplied && automatic.preview == adjustedPath && adjustedPath.existsAsFile()
             && ! baselinePath.existsAsFile(), "automatic written preference not applied");
    require (std::abs ((double) automatic.mastering.report.getProperty ("settings", {}).getProperty ("lowGain", 0) - .8) < .01,
             "automatic preference did not affect sound settings");
    const auto fallbackBaseline = dir.getChildFile ("automatic-fallback.wav");
    const auto sentinel = dir.getChildFile ("do-not-overwrite.wav");
    require (sentinel.replaceWithText ("untouched"), "create automatic fallback sentinel");
    const auto fallback = apex::desktop::runPersonalizedMastering (cli, input, fallbackBaseline, sentinel,
                                       "Transparent", "-14", {}, history, 1, 1, true);
    require (! fallback.preferenceApplied && fallback.preview == fallbackBaseline && fallbackBaseline.existsAsFile()
             && sentinel.loadFileAsString() == "untouched", "automatic preference fallback or overwrite failure");
    history.entries.add ({ 1, 1, 0, 1, "less bass", false });
    const auto tied = apex::desktop::suggestFeedbackPreference (history, 1, 1, success.report);
    require (! tied.revision.changed, "tied preferences must not change audio");
    history.automatic = false;
    require (! apex::desktop::suggestFeedbackPreference (history, 1, 1, success.report).revision.changed, "automatic-off ignored");
    history.automatic = true; history.entries.clear();
    require (! apex::desktop::suggestFeedbackPreference (history, 1, 1, success.report).revision.changed, "reset preferences retained");
    const auto summary = apex::desktop::makeSummary (success.report);
    require (summary.contains ("BEFORE AND AFTER") && summary.contains ("built-in stages, not third-party plugins"), "summary incomplete");
    require (summary.contains ("not a diagnosis of the mix"), "summary must state limits");
    juce::File summaryFile;
    require (apex::desktop::saveSummary (output, summary, summaryFile).wasOk(), "save summary");
    require (summaryFile.loadFileAsString() == summary, "summary contents");
    juce::File duplicate;
    require (apex::desktop::saveSummary (output, "replacement", duplicate).failed(), "summary must not overwrite");
    require (summaryFile.loadFileAsString() == summary, "original summary changed");
    require (input.existsAsFile(), "source file removed");

    // Exercise MP3 through the same subprocess and machine-report path as the UI.
    const juce::File mp3Fixture (juce::String::fromUTF8 (argv[2]));
    const auto mp3Input = dir.getChildFile ("input mp3 song.mp3");
    const auto mp3Output = dir.getChildFile ("mp3 mastered song.wav");
    require (mp3Fixture.copyFileTo (mp3Input), "copy MP3 fixture");
    juce::MemoryBlock mp3Original;
    require (mp3Input.loadFileAsData (mp3Original), "read MP3 fixture");
    const auto mp3Result = apex::desktop::runMastering (cli, mp3Input, mp3Output, "Transparent", "-14");
    if (! mp3Result.started || mp3Result.exitCode != 0)
        std::fprintf (stderr, "%s\n", mp3Result.output.toRawUTF8());
    require (mp3Result.started && mp3Result.exitCode == 0 && mp3Output.existsAsFile(), "MP3 desktop mastering failed");
    require (apex::desktop::validReport (mp3Result.report), "MP3 structured report missing");
    juce::MemoryBlock mp3After;
    require (mp3Input.loadFileAsData (mp3After) && mp3After == mp3Original, "MP3 input changed");

    // A preview is temporary until explicitly exported; export never replaces a file.
    juce::File tempPreview;
    {
        apex::desktop::PreviewFiles temporary;
        require (temporary.create().wasOk(), "create preview directory");
        tempPreview = temporary.newPreviewFile();
        require (output.copyFileTo (tempPreview), "copy sample preview");
        const auto approved = dir.getChildFile ("approved.wav");
        require (! approved.exists(), "preview must not create final output");
        require (apex::desktop::exportApprovedPreview (tempPreview, approved).wasOk(), "export approved preview");
        juce::MemoryBlock expected, exported;
        require (tempPreview.loadFileAsData (expected) && approved.loadFileAsData (exported) && expected == exported, "export differs from preview");
        require (apex::desktop::exportApprovedPreview (tempPreview, approved).failed(), "export overwrote existing output");
        exported.reset();
        require (approved.loadFileAsData (exported) && expected == exported, "existing export changed");
        require (apex::desktop::exportApprovedPreview (tempPreview, input).failed(), "export overwrote input");
        require (apex::desktop::exportApprovedPreview (tempPreview, dir.getChildFile ("wrong.mp3")).failed(), "export accepted wrong format");
    }
    require (! tempPreview.exists(), "temporary preview not cleaned up on normal exit");

    const auto feedbackFile = dir.getChildFile ("feedback.json");
    apex::desktop::FeedbackStore store (feedbackFile);
    apex::desktop::FeedbackData data;
    require (store.load (data).wasOk() && data.automatic && data.entries.isEmpty(), "feedback defaults");
    int preset = 0, target = 0;
    require (! apex::desktop::FeedbackStore::recommend (data, preset, target), "no feedback should not recommend");
    // Version 1 records from previous releases remain readable.
    require (feedbackFile.replaceWithText (R"({"version":1,"automatic":true,"entries":[{"preset":1,"target":1,"rating":5,"reason":3}]})"), "create old feedback");
    require (store.load (data).wasOk() && data.entries.size() == 1 && data.entries[0].rating == 5, "legacy feedback unreadable");
    require (store.record ({ 1, 1, 0, 1, "More warmth and clearer ad-libs" }).wasOk(), "save written feedback without rating");
    require (store.load (data).wasOk() && data.entries.size() == 2 && data.entries[1].description == "More warmth and clearer ad-libs", "written feedback lost");
    require (! apex::desktop::FeedbackStore::recommend (data, preset, target), "unrated text should not affect rating recommendation");
    require (store.record ({ 1, 1, 5, 1, "", false }).wasOk(), "save customized preview rating");
    require (store.load (data).wasOk() && ! apex::desktop::FeedbackStore::recommend (data, preset, target), "customized rating must not be attributed to base preset");

    require (store.record ({ 1, 1, 0, 1, "   " }).failed(), "empty feedback accepted");
    require (store.record ({ 1, 1, 0, 1, juce::String::repeatedString ("x", 1001) }).failed(), "oversized feedback accepted");
    require (store.clear (true).wasOk() && store.load (data).wasOk(), "clear migration test");
    require (store.record ({ 1, 1, 0, 1, {} }).failed(), "invalid rating accepted");
    require (store.record ({ 1, 1, 1, 2, {} }).wasOk() && store.record ({ 1, 1, 2, 2, {} }).wasOk(), "negative ratings");
    require (store.load (data).wasOk() && ! apex::desktop::FeedbackStore::recommend (data, preset, target), "negative ratings must not recommend a pair");
    require (store.record ({ 2, 3, 5, 1, {} }).wasOk(), "first rating");
    require (store.load (data).wasOk() && ! apex::desktop::FeedbackStore::recommend (data, preset, target), "one rating should not select settings");
    require (store.record ({ 2, 3, 4, 2, {} }).wasOk(), "second rating");
    require (store.load (data).wasOk() && apex::desktop::FeedbackStore::recommend (data, preset, target), "positive pair should be recommended");
    require (preset == 2 && target == 3, "wrong preferred settings");
    require (! feedbackFile.loadFileAsString().contains ("input song") && ! feedbackFile.loadFileAsString().contains ("mastered song"), "feedback must not store paths");
    require (store.setAutomatic (false).wasOk() && store.load (data).wasOk() && ! data.automatic, "opt-out did not persist");
    require (store.clear (false).wasOk() && store.load (data).wasOk() && data.entries.isEmpty() && ! data.automatic, "clear must preserve opt-out");
    require (feedbackFile.replaceWithText ("invalid json"), "make malformed feedback");
    require (store.record ({ 1, 1, 5, 1, {} }).failed(), "corrupt feedback must not be overwritten");
    require (feedbackFile.loadFileAsString() == "invalid json", "corrupt feedback unexpectedly changed");
    require (store.clear (false).wasOk() && store.load (data).wasOk() && data.entries.isEmpty() && ! data.automatic, "clear must recover malformed feedback");
    std::puts ("Desktop mastering job tests passed");
}
