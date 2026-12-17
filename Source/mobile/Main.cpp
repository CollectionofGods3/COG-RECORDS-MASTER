// Development prototype: not an Android release. Provider export and lifecycle
// require Android device validation before this can be treated as production.
#define JUCE_CORE_INCLUDE_JNI_HELPERS 1
#include <juce_gui_extra/juce_gui_extra.h>
#include "PreviewSession.h"
#include "AndroidCache.h"
#include "AndroidExport.h"
#include "../desktop/PreviewPlayer.h"
#include "../desktop/FeedbackPreferences.h"

namespace
{
// No import size limit: the private cache copy streams to disk and a full
// disk or failed read fails the import gracefully. Zero means unlimited.
constexpr std::uint64_t importLimit = 0;
// No input length limit: previews are rendered at the full length of the
// imported song. Memory is bounded only by the device and the format's
// inherent sample-count ceiling, not by a configurable duration cap.
constexpr std::uint64_t frameLimit = 0;
constexpr int mobileViewHeight = 1186;


class Worker final : public juce::Thread
{
public:
    explicit Worker (std::function<void()> job) : juce::Thread ("Mobile mastering"), action (std::move (job)) {}
    ~Worker() override { waitForThreadToExit (-1); }
    void run() override { action(); }
private:
    std::function<void()> action;
};

class MobileView final : public juce::Component
{
public:
    MobileView()
    {
        setOpaque (true);
        for (auto* label : { &heading, &explanation, &selected, &status }) addAndMakeVisible (*label);
        heading.setText ("APEX MASTER", juce::dontSendNotification);
        heading.setFont (juce::FontOptions (24.0f, juce::Font::bold));
        explanation.setText ("Prototype: provider export unvalidated.\nLimit: 4,194,304 frames (~87 sec at 48 kHz).", juce::dontSendNotification);
        selected.setText ("No song selected", juce::dontSendNotification);
        status.setText ("Choose a local MP3, WAV, AIFF or FLAC. Some document providers may use the internet.", juce::dontSendNotification);
        for (auto* label : { &explanation, &selected, &status }) label->setJustificationType (juce::Justification::centredLeft);
        for (auto* button : { &choose, &master, &cancelButton, &play, &stop, &exportButton }) addAndMakeVisible (*button);
        for (auto* combo : { &presets, &targets }) addAndMakeVisible (*combo);
        addAndMakeVisible (vocalTune);
        addAndMakeVisible (vocalKey);
        vocalKey.addItem ("Chromatic (nearest note)", 1);
        for (int i = 0; i < 12; ++i) vocalKey.addItem (juce::String (rootNames[i]) + " major", 2 + i);
        for (int i = 0; i < 12; ++i) vocalKey.addItem (juce::String (rootNames[i]) + " minor", 14 + i);
        vocalKey.setSelectedId (1, juce::dontSendNotification);
        vocalKey.setEnabled (false);
        vocalTune.onClick = [this] { updateControls(); };
        for (const auto* name : { "Transparent", "Warm Analog", "Bright & Open", "Punch (Hip-Hop/Afrobeats)", "Vocal Forward", "Loud & Dense" })
            presets.addItem (name, presets.getNumItems() + 1);
        presets.setSelectedId (1);
        targets.addItem ("Streaming  -14 LUFS", 1);
        targets.addItem ("Apple reference  -16 LUFS", 2);
        targets.addItem ("Competitive  -11 LUFS", 3);
        targets.addItem ("Club / DJ  -9 LUFS", 4);
        targets.addItem ("Broadcast  -23 LUFS", 5);
        targets.setSelectedId (1);
        addAndMakeVisible (report);
        addAndMakeVisible (feedbackText);
        addAndMakeVisible (rating);
        addAndMakeVisible (saveFeedback);
        addAndMakeVisible (autoAdapt);
        addAndMakeVisible (clearFeedback);
        feedbackText.setMultiLine (true);
        feedbackText.setInputRestrictions (1000);
        feedbackText.setTextToShowWhenEmpty ("Describe a change, for example more bass", juce::Colours::grey);
        rating.setTextWhenNothingSelected ("Stars (optional)");
        for (int i = 1; i <= 5; ++i) rating.addItem (juce::String (i) + (i == 1 ? " star" : " stars"), i);
        apex::desktop::FeedbackData stored;
        const auto feedbackLoaded = feedbackStore.load (stored);
        autoAdapt.setToggleState (feedbackLoaded.wasOk() && stored.automatic, juce::dontSendNotification);
        if (feedbackLoaded.wasOk() && stored.automatic)
        {
            int savedPreset = 0, savedTarget = 0;
            if (apex::desktop::FeedbackStore::recommend (stored, savedPreset, savedTarget))
            { presets.setSelectedId (savedPreset); targets.setSelectedId (savedTarget); }
        }
        else if (feedbackLoaded.failed()) status.setText (feedbackLoaded.getErrorMessage(), juce::dontSendNotification);
        saveFeedback.onClick = [this] { recordFeedback(); };
        autoAdapt.onClick = [this] {
            const bool enabled = autoAdapt.getToggleState();
            const auto result = feedbackStore.setAutomatic (enabled);
            if (result.failed()) { autoAdapt.setToggleState (! enabled, juce::dontSendNotification); status.setText (result.getErrorMessage(), juce::dontSendNotification); }
            else if (enabled && applyRatingRecommendation())
                status.setText ("Suggested settings from local ratings are selected; you can change them.", juce::dontSendNotification);
        };
        clearFeedback.onClick = [this] { confirmClearFeedback(); };
        report.setMultiLine (true);
        report.setReadOnly (true);
        report.setScrollbarsShown (true);
        report.setText ("The preview report will appear here. Listen and check the result.");
        choose.onClick = [this] { chooseInput(); };
        master.onClick = [this] { startPreview(); };
        cancelButton.onClick = [this] { cancel.store (true); status.setText ("Cancelling…", juce::dontSendNotification); };
        play.onClick = [this] { player.play(); previewListened = true; updateControls(); };
        stop.onClick = [this] { player.stop(); };
        exportButton.onClick = [this] { confirmExport(); };
        const auto created = session.create (apex::mobile::privateCacheRoot());
        ready = created.wasOk();
        if (! ready) status.setText (created.getErrorMessage(), juce::dontSendNotification);
        updateControls();
        setSize (400, mobileViewHeight);
    }

    ~MobileView() override
    {
        cancel.store (true);
        chooser.reset();
        worker.reset(); // joins the worker before session or audio are destroyed
        player.unload();
    }

    void suspend()
    {
        player.stop();
        if (busy) { cancel.store (true); status.setText ("Cancelling because the app went to the background…", juce::dontSendNotification); }
    }

    void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xff11151c)); }
    void resized() override
    {
        auto r = getLocalBounds().reduced (18);
        heading.setBounds (r.removeFromTop (38));
        explanation.setBounds (r.removeFromTop (55));
        r.removeFromTop (7);
        choose.setBounds (r.removeFromTop (48));
        selected.setBounds (r.removeFromTop (42));
        presets.setBounds (r.removeFromTop (48)); r.removeFromTop (8);
        targets.setBounds (r.removeFromTop (48)); r.removeFromTop (8);
        {
            auto vocal = r.removeFromTop (48);
            auto keyArea = vocal.removeFromRight (150);
            vocalTune.setBounds (vocal.reduced (0, 12));
            vocalKey.setBounds (keyArea.reduced (0, 4));
        }
        r.removeFromTop (8);
        master.setBounds (r.removeFromTop (52)); r.removeFromTop (8);
        cancelButton.setBounds (r.removeFromTop (48)); r.removeFromTop (10);
        auto playback = r.removeFromTop (48);
        play.setBounds (playback.removeFromLeft (playback.getWidth() / 2).reduced (0, 2));
        playback.removeFromLeft (8); stop.setBounds (playback.reduced (0, 2));
        r.removeFromTop (8); exportButton.setBounds (r.removeFromTop (48));
        status.setBounds (r.removeFromTop (75)); r.removeFromTop (5);
        report.setBounds (r.removeFromTop (145));
        r.removeFromTop (10);
        feedbackText.setBounds (r.removeFromTop (70)); r.removeFromTop (8);
        rating.setBounds (r.removeFromTop (48)); r.removeFromTop (8);
        saveFeedback.setBounds (r.removeFromTop (48)); r.removeFromTop (8);
        autoAdapt.setBounds (r.removeFromTop (48)); r.removeFromTop (8);
        clearFeedback.setBounds (r.removeFromTop (48));
    }
private:
    void updateControls()
    {
        choose.setEnabled (ready && ! busy);
        presets.setEnabled (! busy); targets.setEnabled (! busy);
        vocalTune.setEnabled (! busy);
        vocalKey.setEnabled (! busy && vocalTune.getToggleState());
        master.setEnabled (ready && sourceReady && ! busy);
        cancelButton.setEnabled (busy);
        play.setEnabled (! busy && preview.existsAsFile());
        stop.setEnabled (! busy && preview.existsAsFile());
       #if JUCE_ANDROID
        exportButton.setEnabled (! busy && preview.existsAsFile() && previewListened);
       #else
        exportButton.setEnabled (false); // provider export is Android-only
       #endif
        feedbackText.setEnabled (! busy && preview.existsAsFile());
        rating.setEnabled (! busy && preview.existsAsFile());
        saveFeedback.setEnabled (! busy && preview.existsAsFile());
        autoAdapt.setEnabled (! busy);
        clearFeedback.setEnabled (! busy);
    }

    void chooseInput()
    {
        if (busy) return;
        chooser = std::make_unique<juce::FileChooser> ("Choose your song", juce::File(), "*.mp3;*.wav;*.aif;*.aiff;*.flac");
        juce::Component::SafePointer<MobileView> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safe] (const juce::FileChooser& fc) {
                if (safe == nullptr || safe->busy) return;
                const auto url = fc.getURLResult();
                if (url.toString (false).isEmpty()) return;
                if (url.getScheme() != "content" && url.getScheme() != "file")
                {
                    safe->status.setText ("Only local file or document-provider selections are supported.", juce::dontSendNotification);
                    return;
                }
                safe->importInput (url, url.getFileName());
            });
    }

    void importInput (juce::URL url, juce::String name)
    {
        player.unload();
        if (preview.existsAsFile()) preview.deleteFile();
        preview = juce::File(); sourceReady = false; lastReport = juce::var();
        inputUri.clear(); previewListened = false; checksPassed = false;
        feedbackText.clear(); rating.setSelectedId (0, juce::dontSendNotification);
        report.setText ("Choose settings and create a private preview.");
        cancel.store (false); busy = true; ++generation; const auto id = generation;
        status.setText ("Copying the selected song to private storage…", juce::dontSendNotification);
        selected.setText (name.isNotEmpty() ? name : "Selected document", juce::dontSendNotification);
        updateControls();
        juce::Component::SafePointer<MobileView> safe (this);
        worker = std::make_unique<Worker> ([this, safe, id, url = std::move (url), name = std::move (name)] {
            session.clearInput();
            auto input = url.createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress));
            auto result = input != nullptr ? session.import (*input, name, importLimit, &cancel)
                                           : juce::Result::fail ("Could not open the selected document.");
            juce::MessageManager::callAsync ([safe, id, result, chosenUri = url.toString (true)] {
                if (safe == nullptr || safe->generation != id) return;
                safe->busy = false; safe->sourceReady = result.wasOk() && ! safe->cancel.load();
                if (safe->sourceReady) safe->inputUri = chosenUri;
                const bool recommended = safe->sourceReady && safe->autoAdapt.getToggleState() && safe->applyRatingRecommendation();
                safe->status.setText (safe->cancel.load() ? "Import cancelled."
                    : result.wasOk() ? (recommended ? "Imported privately. Suggested settings from local ratings are selected; you can change them."
                                                    : "Imported privately. Choose settings and create a preview.")
                                    : result.getErrorMessage(), juce::dontSendNotification);
                safe->updateControls();
            });
        });
        if (! worker->startThread())
        {
            worker.reset(); busy = false;
            status.setText ("Could not start import worker.", juce::dontSendNotification); updateControls();
        }
    }

    static juce::String phaseText (apex::engine::MasteringPhase phase)
    {
        using Phase = apex::engine::MasteringPhase;
        switch (phase)
        {
            case Phase::decoding: return "Reading the song…";
            case Phase::analyzingInput: return "Measuring the original…";
            case Phase::rendering: return "Creating preview…";
            case Phase::analyzingOutput: return "Measuring the preview…";
            case Phase::writing: return "Writing private preview…";
            case Phase::verifying: return "Checking the written preview…";
            case Phase::publishing: return "Finishing private preview…";
        }
        return "Processing…";
    }

    bool applyRatingRecommendation()
    {
        apex::desktop::FeedbackData stored;
        int preset = 0, target = 0;
        if (feedbackStore.load (stored).wasOk() && stored.automatic
            && apex::desktop::FeedbackStore::recommend (stored, preset, target))
        {
            presets.setSelectedId (preset, juce::dontSendNotification);
            targets.setSelectedId (target, juce::dontSendNotification);
            return true;
        }
        return false;
    }

    void startPreview()
    {
        if (! sourceReady || busy) return;
        const int presetId = presets.getSelectedId(), targetId = targets.getSelectedId();
        if (presetId < 1 || presetId > 6 || targetId < 1 || targetId > 5) return;
        const auto preset = presets.getText();
        const float target = std::array<float, 5> { -14, -16, -11, -9, -23 }[static_cast<size_t> (targetId - 1)];
        apex::desktop::FeedbackData remembered;
        auto loaded = juce::Result::ok();
        if (autoAdapt.getToggleState()) loaded = feedbackStore.load (remembered);
        const bool autoWritten = autoAdapt.getToggleState() && loaded.wasOk() && remembered.automatic;
        const auto notice = loaded.failed() ? "Saved preferences unavailable; baseline preview used. " + loaded.getErrorMessage() : juce::String();
        beginPreview (preset, target, {}, notice, presetId, targetId, false, remembered, autoWritten);
    }

    void beginPreview (juce::String preset, float target, juce::StringArray overrides, juce::String notice,
                       int presetId, int targetId, bool customized, apex::desktop::FeedbackData remembered,
                       bool autoWritten)
    {
        if (! sourceReady || busy) return;
        player.stop(); cancel.store (false); busy = true;
        ++generation; const auto id = generation;
        status.setText ("Starting…", juce::dontSendNotification); updateControls();
        juce::Component::SafePointer<MobileView> safe (this);
        // Read UI state on the message thread; the worker only sees values.
        apex::treatment::TreatmentConfig treatment;
        treatment.enabled = vocalTune.getToggleState();
        treatment.scaleMask = scaleMaskFor (vocalKey.getSelectedId());
        worker = std::make_unique<Worker> ([this, safe, id, preset = std::move (preset), target,
                                           overrides = std::move (overrides), notice = std::move (notice),
                                           presetId, targetId, customized, remembered = std::move (remembered),
                                           autoWritten, treatment] () mutable {
            const auto progress = [safe, id] (auto phase) {
                juce::MessageManager::callAsync ([safe, id, phase] {
                    if (safe != nullptr && safe->busy && safe->generation == id && ! safe->cancel.load())
                        safe->status.setText (phaseText (phase), juce::dontSendNotification);
                });
            };
            auto result = session.render (preset, target, frameLimit, &cancel, progress, overrides, &treatment);
            bool actuallyCustomized = customized;
            if (autoWritten && result.status.wasOk() && ! cancel.load())
            {
                const auto preference = apex::desktop::suggestFeedbackPreference (remembered, presetId, targetId, result.mastering.report);
                if (preference.revision.supported && preference.revision.changed)
                {
                    auto adjusted = session.render (preset, preference.revision.target.getFloatValue(), frameLimit,
                                                    &cancel, progress, preference.revision.overrides);
                    if (adjusted.status.wasOk() && ! cancel.load())
                    {
                        result.file.deleteFile();
                        result = std::move (adjusted);
                        actuallyCustomized = true;
                        notice = "Applied saved written preferences (whole mix, not AI):\n" + preference.revision.message;
                    }
                    else
                    {
                        if (adjusted.file != juce::File()) adjusted.file.deleteFile();
                        if (! cancel.load())
                            notice = "Saved written preferences could not be applied; baseline preview retained.";
                    }
                }
            }
            juce::MessageManager::callAsync ([safe, id, result = std::move (result), notice = std::move (notice),
                                               presetId, targetId, actuallyCustomized] {
                if (safe == nullptr || safe->generation != id) return;
                safe->busy = false;
                if (safe->cancel.load())
                {
                    if (result.file != juce::File()) result.file.deleteFile();
                    safe->status.setText ("Preview cancelled; the previous preview is unchanged.", juce::dontSendNotification);
                }
                else if (result.status.wasOk())
                {
                    const auto old = safe->preview;
                    safe->player.unload();
                    const auto loaded = safe->player.load (result.file);
                    if (loaded.wasOk())
                    {
                        safe->preview = result.file;
                        if (old.existsAsFile() && old != result.file) old.deleteFile();
                        safe->lastReport = result.mastering.report;
                        safe->previewListened = false;
                        safe->checksPassed = result.mastering.exitCode == 0;
                        safe->usedPreset = presetId; safe->usedTarget = targetId;
                        safe->previewCustomized = actuallyCustomized;
                        safe->feedbackText.clear(); safe->rating.setSelectedId (0, juce::dontSendNotification);
                        safe->status.setText (result.mastering.exitCode == 0
                            ? "Private preview ready. Listen before approving a save."
                            : "Preview ready, but output checks FAILED. Listen and review the report.", juce::dontSendNotification);
                        juce::String treatmentNote;
                        if (result.mastering.report.isObject())
                        {
                            const auto message = result.mastering.report.getProperty ("vocalTreatment", {})
                                                        .getProperty ("message", "").toString();
                            if (message.isNotEmpty()) treatmentNote = "VOCAL TREATMENT\n" + message + "\n\n";
                        }
                        safe->report.setText ((notice.isNotEmpty() ? notice + "\n\n" : juce::String()) + treatmentNote
                            + result.mastering.output.upToFirstOccurrenceOf ("APEX_MACHINE_REPORT:", false, false));
                    }
                    else
                    {
                        result.file.deleteFile();
                        if (old.existsAsFile()) safe->player.load (old);
                        safe->status.setText ("Could not play the new preview; the previous preview is retained. " + loaded.getErrorMessage(), juce::dontSendNotification);
                    }
                }
                else safe->status.setText ("Preview failed; the previous preview is unchanged. " + result.status.getErrorMessage(), juce::dontSendNotification);
                safe->updateControls();
            });
        });
        if (! worker->startThread())
        {
            worker.reset(); busy = false;
            status.setText ("Could not start mastering worker; the previous preview is unchanged.", juce::dontSendNotification); updateControls();
        }
    }

    void recordFeedback()
    {
        if (busy || ! preview.existsAsFile() || ! lastReport.isObject()) return;
        const auto text = feedbackText.getText().trim();
        const auto stored = feedbackStore.record ({ usedPreset, usedTarget, rating.getSelectedId(), 1, text, ! previewCustomized });
        if (stored.failed()) { status.setText (stored.getErrorMessage(), juce::dontSendNotification); return; }
        rating.setSelectedId (0, juce::dontSendNotification);
        if (text.isEmpty()) { status.setText ("Rating saved locally; the preview is unchanged.", juce::dontSendNotification); return; }
        const auto plan = apex::desktop::planFeedbackRevision (text, lastReport);
        if (! plan.supported || ! plan.changed)
        {
            status.setText ("Feedback saved; no audio change was made.", juce::dontSendNotification);
            report.setText (plan.message);
            return;
        }
        const auto preset = lastReport.getProperty ("preset", "").toString();
        if (preset.isEmpty()) { status.setText ("Previous preview settings are unavailable.", juce::dontSendNotification); return; }
        beginPreview (preset, plan.target.getFloatValue(), plan.overrides, plan.message, usedPreset, usedTarget,
                      true, {}, false);
    }

    void confirmExport()
    {
       #if JUCE_ANDROID
        if (busy || ! preview.existsAsFile() || ! previewListened) return;
        const auto approvedPreview = preview;
        auto message = juce::String ("Create a new WAV document from this preview? The provider may use a network. "
                                     "If saving is interrupted, an empty or partial document may remain. ");
        if (! checksPassed) message += "WARNING: the output checks failed. ";
        if (feedbackText.getText().trim().isNotEmpty()) message += "WARNING: written feedback in the box has not been applied to this preview. ";
        message += "Listen and review before you continue.";
        juce::Component::SafePointer<MobileView> safe (this);
        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::WarningIcon, "Approve preview and save?",
            message, "Choose location", "Cancel", nullptr, juce::ModalCallbackFunction::create ([safe, approvedPreview] (int choice) {
                if (choice == 1 && safe != nullptr && ! safe->busy && safe->preview == approvedPreview && safe->previewListened)
                    safe->chooseExportDestination (approvedPreview);
            }));
       #endif
    }

   #if JUCE_ANDROID
    void chooseExportDestination (juce::File approvedPreview)
    {
        // JUCE's Android save chooser uses ACTION_CREATE_DOCUMENT. The random
        // suggested name reduces collisions; the provider must honor Android's
        // create-new contract. It is not a defense against a dishonest provider.
        const auto suggested = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("Apex-master-" + juce::Uuid().toString() + ".wav");
        chooser = std::make_unique<juce::FileChooser> ("Save approved WAV as a new document", suggested, "*.wav");
        juce::Component::SafePointer<MobileView> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
            [safe, approvedPreview] (const juce::FileChooser& fc) {
                if (safe == nullptr || safe->busy || safe->preview != approvedPreview || ! safe->previewListened) return;
                const auto destination = fc.getURLResult();
                const auto uri = destination.toString (true);
                if (uri.isEmpty()) { safe->status.setText ("Save cancelled; the preview is unchanged.", juce::dontSendNotification); return; }
                if (destination.getScheme() != "content" || uri == safe->inputUri || safe->inputUri.isEmpty())
                {
                    safe->status.setText ("Unsafe destination rejected. A document may have been created by the picker; check the selected location.", juce::dontSendNotification);
                    return;
                }
                safe->startExport (approvedPreview, uri);
            });
    }

    void startExport (juce::File approvedPreview, juce::String destinationUri)
    {
        player.stop(); cancel.store (false); busy = true; ++generation; const auto id = generation;
        status.setText ("Saving approved WAV; an interrupted save may leave a partial document…", juce::dontSendNotification);
        updateControls();
        juce::Component::SafePointer<MobileView> safe (this);
        worker = std::make_unique<Worker> ([this, safe, id, approvedPreview, destinationUri] {
            apex::mobile::AndroidExportDestination destination (destinationUri);
            const auto result = destination.isReady()
                ? apex::mobile::copyApprovedPreview (approvedPreview, destination, &cancel)
                : apex::mobile::ExportResult { false, "Could not open the new document. It may be empty or incomplete; check the selected location." };
            juce::MessageManager::callAsync ([safe, id, result] {
                if (safe == nullptr || safe->generation != id) return;
                safe->busy = false;
                safe->status.setText (result.message, juce::dontSendNotification);
                safe->updateControls();
            });
        });
        if (! worker->startThread())
        {
            worker.reset(); busy = false;
            status.setText ("Could not start saving. An empty document may have been created; check the selected location.", juce::dontSendNotification);
            updateControls();
        }
    }
   #endif

    void confirmClearFeedback()
    {
        juce::Component::SafePointer<MobileView> safe (this);
        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Clear local feedback?",
            "This deletes local ratings and written notes, not your songs or previews.", "Clear", "Cancel", nullptr,
            juce::ModalCallbackFunction::create ([safe] (int choice) {
                if (safe == nullptr || choice != 1 || safe->busy) return;
                const auto result = safe->feedbackStore.clear (safe->autoAdapt.getToggleState());
                safe->status.setText (result.wasOk() ? "Local feedback cleared." : result.getErrorMessage(), juce::dontSendNotification);
            }));
    }

    juce::Label heading, explanation, selected, status;
    juce::TextButton choose { "Choose song" }, master { "Create preview" }, cancelButton { "Cancel processing" },
                     play { "Play" }, stop { "Stop" }, exportButton { "Approve and save WAV" },
                     saveFeedback { "Save feedback and revise" }, clearFeedback { "Clear local feedback" };
    juce::ToggleButton autoAdapt { "Use local preferences for future previews" };
    juce::ToggleButton vocalTune { "Vocal tune (experimental)" };
    juce::ComboBox vocalKey;
    static constexpr const char* rootNames[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

    static unsigned scaleMaskFor (int selectedId)
    {
        if (selectedId <= 1) return 0xfffU; // chromatic
        const int index = selectedId - 2;
        const int root = index % 12;
        const bool minor = index >= 12;
        static constexpr int majorIntervals[7] = { 0, 2, 4, 5, 7, 9, 11 };
        static constexpr int minorIntervals[7] = { 0, 2, 3, 5, 7, 8, 10 };
        unsigned mask = 0;
        for (int i = 0; i < 7; ++i)
            mask |= 1u << ((root + (minor ? minorIntervals[i] : majorIntervals[i])) % 12);
        return mask;
    }
    juce::ComboBox presets, targets, rating;
    juce::TextEditor report, feedbackText;
    apex::desktop::FeedbackStore feedbackStore { apex::desktop::FeedbackStore::defaultFile() };
    juce::var lastReport;
    int usedPreset = 0, usedTarget = 0;
    bool previewCustomized = false;
    apex::mobile::PreviewSession session;
    apex::desktop::PreviewPlayer player;
    juce::File preview;
    std::unique_ptr<juce::FileChooser> chooser;
    std::unique_ptr<Worker> worker;
    std::atomic<bool> cancel { false };
    juce::String inputUri;
    bool ready = false, sourceReady = false, busy = false, previewListened = false, checksPassed = false;
    unsigned generation = 0;
};

class MobileWindow final : public juce::DocumentWindow
{
public:
    MobileWindow() : juce::DocumentWindow ("Apex Master prototype", juce::Colours::black, 0)
    {
        auto view = std::make_unique<MobileView>();
        mobile = view.get();
        auto viewport = std::make_unique<juce::Viewport>();
        viewport->setViewedComponent (view.release(), true);
        viewport->setScrollBarsShown (true, false);
        setContentOwned (viewport.release(), true);
       #if JUCE_ANDROID || JUCE_IOS
        setFullScreen (true);
       #else
        centreWithSize (420, 820);
       #endif
        setVisible (true);
    }
    void resized() override
    {
        juce::DocumentWindow::resized();
        if (auto* viewport = dynamic_cast<juce::Viewport*> (getContentComponent()))
            if (mobile != nullptr) mobile->setSize (std::max (1, viewport->getWidth() - 12), mobileViewHeight);
    }
    void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
    void suspend() { if (mobile != nullptr) mobile->suspend(); }
private:
    MobileView* mobile = nullptr; // owned by the viewport
};

class MobileApp final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return "Apex Master Prototype"; }
    const juce::String getApplicationVersion() override { return "0.1.0"; }
    void initialise (const juce::String&) override { window = std::make_unique<MobileWindow>(); }
    void shutdown() override { window.reset(); }
    void systemRequestedQuit() override { quit(); }
    void suspended() override { if (window) window->suspend(); }
private:
    std::unique_ptr<MobileWindow> window;
};
} // namespace

START_JUCE_APPLICATION (MobileApp)
