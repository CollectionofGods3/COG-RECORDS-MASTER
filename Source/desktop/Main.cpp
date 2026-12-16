#include <juce_gui_extra/juce_gui_extra.h>
#include "MasteringJob.h"
#include "MasteringReport.h"
#include "Feedback.h"
#include "FeedbackRevision.h"
#include "PersonalizedJob.h"
#include "PreviewFiles.h"
#include "PreviewPlayer.h"
#include "LocalAiRunner.h"

namespace
{
constexpr auto background = 0xff11151c;
constexpr auto accent = 0xffe8b04a;

class JobThread final : public juce::Thread
{
public:
    using Callback = std::function<void (apex::desktop::PersonalizedJobResult)>;

    JobThread (juce::File engineIn, juce::File inputIn, juce::File outputIn, juce::File adjustedIn,
               juce::String presetIn, juce::String targetIn, juce::StringArray overridesIn,
               apex::desktop::FeedbackData feedbackIn, int presetIdIn, int targetIdIn,
               bool applyPreferencesIn, Callback callbackIn)
        : Thread ("Master song"), engine (std::move (engineIn)), input (std::move (inputIn)),
          output (std::move (outputIn)), adjusted (std::move (adjustedIn)), preset (std::move (presetIn)),
          target (std::move (targetIn)), overrides (std::move (overridesIn)), feedback (std::move (feedbackIn)),
          presetId (presetIdIn), targetId (targetIdIn), applyPreferences (applyPreferencesIn), callback (std::move (callbackIn)) {}

    ~JobThread() override { waitForThreadToExit (-1); }
    void run() override
    {
        auto result = apex::desktop::runPersonalizedMastering (engine, input, output, adjusted, preset, target,
                                                                 overrides, feedback, presetId, targetId, applyPreferences);
        juce::MessageManager::callAsync ([cb = callback, r = std::move (result)]() mutable { cb (std::move (r)); });
    }
private:
    juce::File engine, input, output, adjusted;
    juce::String preset, target;
    juce::StringArray overrides;
    apex::desktop::FeedbackData feedback;
    int presetId, targetId;
    bool applyPreferences;
    Callback callback;
};

// Runs the optional local llama.cpp interpretation off the UI thread.
class LocalAiThread final : public juce::Thread
{
public:
    explicit LocalAiThread (std::function<void()> job) : juce::Thread ("Local AI"), action (std::move (job)) {}
    ~LocalAiThread() override { waitForThreadToExit (-1); }
    void run() override { action(); }
private:
    std::function<void()> action;
};

class MasteringView final : public juce::Component
{
public:
    MasteringView()
    {
        setOpaque (true);
        for (auto* l : { &inputTitle, &presetTitle, &targetTitle, &status, &intro, &inputPath })
        {
            addAndMakeVisible (*l);
            l->setColour (juce::Label::textColourId, juce::Colour (0xffe8ecf2));
        }
        inputTitle.setText ("1   CHOOSE YOUR SONG", juce::dontSendNotification);
        presetTitle.setText ("SOUND", juce::dontSendNotification);
        targetTitle.setText ("LOUDNESS REFERENCE", juce::dontSendNotification);
        intro.setText ("Master a finished mono or stereo mix on your computer. Your audio stays here.", juce::dontSendNotification);
        status.setText ("Choose a song to begin. Listen before saving your 24-bit WAV.", juce::dontSendNotification);
        inputPath.setText ("No song selected", juce::dontSendNotification);
        for (auto* l : { &inputTitle, &presetTitle, &targetTitle })
        {
            l->setColour (juce::Label::textColourId, juce::Colour (accent));
            l->setFont (juce::FontOptions (13.0f, juce::Font::bold));
        }
        for (auto* l : { &inputPath, &intro })
            l->setColour (juce::Label::textColourId, juce::Colour (0xffa7b2c2));

        addAndMakeVisible (chooseInput);
        addAndMakeVisible (playPreview);
        addAndMakeVisible (stopPreview);
        addAndMakeVisible (approve);
        addAndMakeVisible (start);
        chooseInput.onClick = [this] { selectInput(); };
        playPreview.onClick = [this] { playCurrentPreview(); };
        stopPreview.onClick = [this] { previewPlayer.stop(); };
        approve.onClick = [this] { approvePreview(); };
        start.onClick = [this] { startMastering(); };
        start.setColour (juce::TextButton::buttonColourId, juce::Colour (accent));
        start.setColour (juce::TextButton::textColourOffId, juce::Colour (background));
        start.setEnabled (false);
        playPreview.setEnabled (false);
        stopPreview.setEnabled (false);
        approve.setEnabled (false);

        addAndMakeVisible (presets);
        for (const auto* name : { "Transparent", "Warm Analog", "Bright & Open", "Punch (Hip-Hop/Afrobeats)", "Vocal Forward", "Loud & Dense" })
            presets.addItem (name, presets.getNumItems() + 1);
        presets.setSelectedId (1);
        addAndMakeVisible (targets);
        targets.addItem ("Streaming  -14 LUFS", 1);
        targets.addItem ("Apple reference  -16 LUFS", 2);
        targets.addItem ("Competitive  -11 LUFS", 3);
        targets.addItem ("Club / DJ  -9 LUFS", 4);
        targets.addItem ("Broadcast  -23 LUFS", 5);
        targets.setSelectedId (1);

        addAndMakeVisible (report);
        report.setMultiLine (true);
        report.setReadOnly (true);
        report.setScrollbarsShown (true);
        report.setText ("The mastering report will appear here. Always listen to and independently check the result.");
        report.setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff1c2330));
        report.setColour (juce::TextEditor::textColourId, juce::Colour (0xffd8e0ed));
        addAndMakeVisible (feedbackTitle);
        feedbackTitle.setText ("YOUR FEEDBACK  (local; limited whole-mix requests only)", juce::dontSendNotification);
        feedbackTitle.setColour (juce::Label::textColourId, juce::Colour (accent));
        feedbackTitle.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        addAndMakeVisible (rating);
        for (int i = 1; i <= 5; ++i) rating.addItem (juce::String (i) + (i == 1 ? " - Poor" : i == 5 ? " - Excellent" : " stars"), i);
        rating.setTextWhenNothingSelected ("Your rating");
        addAndMakeVisible (feedbackDescription);
        feedbackDescription.setMultiLine (true);
        feedbackDescription.setScrollbarsShown (true);
        feedbackDescription.setInputRestrictions (1000);
        feedbackDescription.setTextToShowWhenEmpty ("Describe your feedback: e.g. more bass, less bright", juce::Colour (0xff9ba9ba));
        feedbackDescription.setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff1c2330));
        feedbackDescription.setColour (juce::TextEditor::textColourId, juce::Colour (0xffd8e0ed));
        addAndMakeVisible (saveFeedback);
        addAndMakeVisible (localAi);
        const auto localAiLoaded = localAiSettings.load();
        if (localAiLoaded.failed())
        {
            localAiSettings = {};
            status.setText (localAiLoaded.getErrorMessage(), juce::dontSendNotification);
        }
        localAi.setToggleState (localAiSettings.enabled && localAiSettings.configured(), juce::dontSendNotification);
        localAi.onClick = [this] { configureLocalAiToggle(); };
        saveFeedback.onClick = [this] { recordFeedback(); };
        addAndMakeVisible (autoAdapt);
        addAndMakeVisible (clearFeedback);
        autoAdapt.setColour (juce::ToggleButton::textColourId, juce::Colour (0xffe8ecf2));
        apex::desktop::FeedbackData feedback;
        const auto loaded = feedbackStore.load (feedback);
        autoAdapt.setToggleState (loaded.wasOk() ? feedback.automatic : false, juce::dontSendNotification);
        if (loaded.failed()) status.setText (loaded.getErrorMessage(), juce::dontSendNotification);
        else applyRecommendation (feedback);
        autoAdapt.onClick = [this] {
            const bool wanted = autoAdapt.getToggleState();
            const auto result = feedbackStore.setAutomatic (wanted);
            if (result.failed()) { autoAdapt.setToggleState (! wanted, juce::dontSendNotification); alert ("Feedback", result.getErrorMessage()); }
        };
        clearFeedback.onClick = [this] { confirmClearFeedback(); };
        updateFeedbackControls();
        setSize (820, 750);
    }

    bool isBusy() const { return busy; }
    bool hasUnsavedPreview() const { return preview.existsAsFile() && ! previewExported; }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (background));
        g.setColour (juce::Colour (accent));
        g.setFont (juce::FontOptions (27.0f, juce::Font::bold));
        g.drawText ("APEX MASTER", 28, 18, getWidth() - 56, 36, juce::Justification::centredLeft);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (28);
        area.removeFromTop (46);
        intro.setBounds (area.removeFromTop (27));
        area.removeFromTop (12);
        inputTitle.setBounds (area.removeFromTop (22));
        auto row = area.removeFromTop (38);
        chooseInput.setBounds (row.removeFromRight (140));
        inputPath.setBounds (row.withTrimmedRight (8));
        area.removeFromTop (12);
        area.removeFromTop (16);
        row = area.removeFromTop (65);
        auto left = row.removeFromLeft ((row.getWidth() - 16) / 2);
        row.removeFromLeft (16);
        presetTitle.setBounds (left.removeFromTop (23));
        presets.setBounds (left.removeFromTop (36));
        targetTitle.setBounds (row.removeFromTop (23));
        targets.setBounds (row.removeFromTop (36));
        area.removeFromTop (12);
        start.setBounds (area.removeFromTop (44));
        area.removeFromTop (8);
        row = area.removeFromTop (36);
        playPreview.setBounds (row.removeFromLeft (115));
        row.removeFromLeft (8);
        stopPreview.setBounds (row.removeFromLeft (115));
        row.removeFromLeft (8);
        approve.setBounds (row.removeFromRight (180));
        area.removeFromTop (8);
        status.setBounds (area.removeFromTop (32));
        area.removeFromTop (8);
        area.removeFromBottom (8);
        auto feedbackArea = area.removeFromBottom (170);
        feedbackTitle.setBounds (feedbackArea.removeFromTop (25));
        auto feedbackRow = feedbackArea.removeFromTop (36);
        auto saveArea = feedbackRow.removeFromRight (130);
        rating.setBounds (feedbackRow.removeFromLeft (145));
        feedbackRow.removeFromLeft (8);
        feedbackRow.removeFromRight (8);
        localAi.setBounds (feedbackRow);
        saveFeedback.setBounds (saveArea);
        feedbackArea.removeFromTop (5);
        feedbackDescription.setBounds (feedbackArea.removeFromTop (58));
        feedbackArea.removeFromTop (7);
        auto bottom = feedbackArea.removeFromTop (34);
        clearFeedback.setBounds (bottom.removeFromRight (130));
        autoAdapt.setBounds (bottom);
        area.removeFromBottom (8);
        report.setBounds (area);
    }

private:
    void alert (const juce::String& title, const juce::String& message)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, title, message);
    }

    void selectInput (bool confirmed = false)
    {
        if (! confirmed && hasUnsavedPreview())
        {
            juce::Component::SafePointer<MasteringView> safe (this);
            juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Discard preview?",
                "Choosing another song discards the current unsaved preview. Save it first if you want to keep it.",
                "Choose another song", "Cancel", nullptr, juce::ModalCallbackFunction::create ([safe] (int choice) {
                    if (safe != nullptr && choice == 1) safe->selectInput (true);
                }));
            return;
        }
        chooser = std::make_unique<juce::FileChooser> ("Choose your finished mix", juce::File(), "*.wav;*.aif;*.aiff;*.flac;*.mp3");
        juce::Component::SafePointer<MasteringView> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safe] (const juce::FileChooser& fc) {
                if (safe == nullptr) return;
                const auto selected = fc.getResult();
                if (! selected.existsAsFile()) return;
                safe->previewPlayer.unload();
                if (safe->preview.existsAsFile()) safe->preview.deleteFile();
                safe->preview = juce::File();
                safe->previewPlayable = false;
                safe->previewExported = false;
                safe->previewListened = false;
                safe->lastReport = juce::var();
                safe->input = selected;
                safe->canRate = false;
                safe->updateFeedbackControls();
                apex::desktop::FeedbackData feedback;
                const bool applied = safe->feedbackStore.load (feedback).wasOk() && safe->applyRecommendation (feedback);
                safe->output = selected.getSiblingFile (selected.getFileNameWithoutExtension() + "_master.wav").getNonexistentSibling();
                safe->inputPath.setText (selected.getFullPathName(), juce::dontSendNotification);
                safe->status.setText (applied ? "Applied settings from local ratings. Check or change them before mastering."
                                             : "Ready. Check the sound and loudness reference, then master your song.", juce::dontSendNotification);
                safe->start.setEnabled (true);
                safe->updatePreviewControls();
            });
    }

    void updatePreviewControls()
    {
        const bool hasPreview = ! busy && preview.existsAsFile();
        playPreview.setEnabled (hasPreview);
        stopPreview.setEnabled (hasPreview && previewPlayable);
        approve.setEnabled (hasPreview && previewListened);
    }

    void playCurrentPreview()
    {
        if (busy || ! preview.existsAsFile()) return;
        if (! previewPlayable)
        {
            const auto result = previewPlayer.load (preview);
            if (result.failed()) { alert ("Playback unavailable", result.getErrorMessage()); return; }
            previewPlayable = true;
        }
        previewPlayer.play();
        previewListened = true;
        status.setText ("Playing preview. Listen, then approve and save if you are happy.", juce::dontSendNotification);
        updatePreviewControls();
    }

    void setControlsEnabled (bool enabled)
    {
        juce::Component* controls[] { &chooseInput, &start, &presets, &targets, &autoAdapt, &clearFeedback, &localAi };
        for (auto* c : controls) c->setEnabled (enabled);
        updateFeedbackControls();
        updatePreviewControls();
    }

    void startMastering (bool confirmed = false)
    {
        if (busy || ! input.existsAsFile()) return;
        if (! confirmed && hasUnsavedPreview())
        {
            juce::Component::SafePointer<MasteringView> safe (this);
            juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Replace preview?",
                "Creating a new preview replaces your unsaved preview if it succeeds. Continue?",
                "Create preview", "Cancel", nullptr, juce::ModalCallbackFunction::create ([safe] (int choice) {
                    if (safe != nullptr && choice == 1) safe->startMastering (true);
                }));
            return;
        }
        static const char* targetValues[] = { "-14", "-16", "-11", "-9", "-23" };
        const int idx = juce::jlimit (0, 4, targets.getSelectedItemIndex());
        launchMastering (presets.getText(), targetValues[idx], {}, {}, presets.getSelectedId(), targets.getSelectedId(), false);
    }

    void launchMastering (const juce::String& preset, const juce::String& target,
                          juce::StringArray overrides, const juce::String& revision,
                          int presetId, int targetId, bool customized)
    {
        if (busy || ! input.existsAsFile()) return;
        const auto tempResult = previewFiles.create();
        if (tempResult.failed())
        {
            if (customized) { canRate = true; rating.setSelectedId (0, juce::dontSendNotification); updateFeedbackControls(); }
            alert ("Cannot create preview", tempResult.getErrorMessage()); return;
        }
        jobOutput = previewFiles.newPreviewFile();
        const auto adjustedOutput = previewFiles.newPreviewFile();
        apex::desktop::FeedbackData remembered;
        const bool useWrittenPreferences = ! customized && autoAdapt.getToggleState()
                                           && feedbackStore.load (remembered).wasOk() && remembered.automatic;
        previewPlayer.stop();
        const auto engine = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getSiblingFile (
           #if JUCE_WINDOWS
            "apex-master-cli.exe"
           #else
            "apex-master-cli"
           #endif
        );
        jobPreset = presetId;
        jobTarget = targetId;
        jobCustomized = customized;
        jobRevision = revision;
        busy = true;
        setControlsEnabled (false);
        status.setText ("Mastering... please keep this window open. Long songs can take several minutes.", juce::dontSendNotification);
        report.setText (revision.isNotEmpty() ? revision + "\n\nCreating revised preview locally. Please wait."
                                              : "Processing your song locally. Please wait.");
        juce::Component::SafePointer<MasteringView> safe (this);
        worker = std::make_unique<JobThread> (engine, input, jobOutput, adjustedOutput, preset, target,
            std::move (overrides), std::move (remembered), presetId, targetId, useWrittenPreferences,
            [safe] (apex::desktop::PersonalizedJobResult result) {
                if (safe != nullptr) safe->finishMastering (std::move (result));
            });
        if (! worker->startThread())
        {
            worker.reset();
            busy = false;
            if (jobCustomized) { canRate = true; rating.setSelectedId (0, juce::dontSendNotification); }
            setControlsEnabled (true);
            status.setText ("Could not start the background task. Please try again.", juce::dontSendNotification);
        }
    }

    void finishMastering (apex::desktop::PersonalizedJobResult completed)
    {
        worker.reset();
        busy = false;
        jobOutput = completed.preview;
        if (completed.preferenceNotice.isNotEmpty()) jobRevision = completed.preferenceNotice;
        jobCustomized = jobCustomized || completed.preferenceApplied;
        auto& result = completed.mastering;
        const bool rendered = result.started && (result.exitCode == 0 || result.exitCode == 3 || result.exitCode == 4)
                           && apex::desktop::validReport (result.report) && jobOutput.existsAsFile();
        if (! rendered)
        {
            jobOutput.deleteFile();
            if (jobCustomized) { canRate = true; rating.setSelectedId (0, juce::dontSendNotification); }
            status.setText (preview.existsAsFile() ? "New preview failed; the previous preview is still available."
                                                   : "Mastering failed. Your original song was not changed.", juce::dontSendNotification);
            report.setText (result.output);
            setControlsEnabled (true);
            return;
        }

        previewPlayer.unload();
        if (preview.existsAsFile()) preview.deleteFile();
        preview = jobOutput;
        previewExported = false;
        previewListened = false;
        usedPreset = jobPreset;
        usedTarget = jobTarget;
        checksPassed = result.exitCode == 0;
        lastReport = result.report;
        previewCustomized = jobCustomized;
        summary = (jobRevision.isNotEmpty() ? jobRevision + "\n\n" : juce::String()) + apex::desktop::makeSummary (result.report);
        report.setText (summary + "\nENGINE LOG\n" + result.output);
        const auto playback = previewPlayer.load (preview);
        previewPlayable = playback.wasOk();
        if (playback.failed())
            status.setText ("Playback unavailable. Press Play to retry. " + playback.getErrorMessage(), juce::dontSendNotification);
        else if (! checksPassed)
            status.setText ("Preview ready, but checks FAILED. Listen and review the report.", juce::dontSendNotification);
        else
            status.setText ("Preview ready. Listen, then approve and save if you are happy.", juce::dontSendNotification);
        canRate = true;
        rating.setSelectedId (0, juce::dontSendNotification);
        feedbackDescription.clear();
        setControlsEnabled (true);
    }

    void approvePreview()
    {
        if (busy || ! preview.existsAsFile()) return;
        if (feedbackDescription.getText().trim().isNotEmpty())
        {
            juce::Component::SafePointer<MasteringView> safe (this);
            juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::WarningIcon, "Written feedback not applied",
                "This feedback has not been applied to the current preview. Save the preview anyway?",
                "Continue", "Cancel", nullptr, juce::ModalCallbackFunction::create ([safe] (int choice) {
                    if (safe != nullptr && choice == 1) safe->confirmChecksAndSave();
                }));
            return;
        }
        confirmChecksAndSave();
    }

    void confirmChecksAndSave()
    {
        if (busy || ! preview.existsAsFile()) return;
        if (! checksPassed)
        {
            juce::Component::SafePointer<MasteringView> safe (this);
            juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::WarningIcon, "Checks failed",
                "This preview did not pass the automatic output checks. Save it anyway?",
                "Save anyway", "Cancel", nullptr, juce::ModalCallbackFunction::create ([safe] (int choice) {
                    if (safe != nullptr && choice == 1) safe->chooseApprovedDestination();
                }));
            return;
        }
        chooseApprovedDestination();
    }

    void chooseApprovedDestination()
    {
        chooser = std::make_unique<juce::FileChooser> ("Save approved mastered WAV", output, "*.wav");
        juce::Component::SafePointer<MasteringView> safe (this);
        const auto approvedPreview = preview;
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
            [safe, approvedPreview] (const juce::FileChooser& fc) {
                if (safe == nullptr || safe->busy || safe->preview != approvedPreview
                    || ! safe->preview.existsAsFile() || ! safe->previewListened) return;
                auto selected = fc.getResult();
                if (selected == juce::File()) return;
                if (! selected.hasFileExtension ("wav")) selected = selected.withFileExtension ("wav");
                const auto saved = apex::desktop::exportApprovedPreview (safe->preview, selected);
                if (saved.failed()) { safe->alert ("Master not saved", saved.getErrorMessage()); return; }
                safe->output = selected;
                safe->previewExported = true;
                juce::File summaryFile;
                const auto written = apex::desktop::saveSummary (selected, safe->summary, summaryFile);
                safe->status.setText (written.wasOk() ? "Approved master and summary saved."
                                                      : "Master saved, but its summary could not be saved.", juce::dontSendNotification);
                if (written.failed()) safe->alert ("Summary not saved", written.getErrorMessage());
            });
    }

    void updateFeedbackControls()
    {
        rating.setEnabled (! busy && canRate);
        feedbackDescription.setEnabled (! busy && canRate);
        saveFeedback.setEnabled (! busy && canRate);
    }

    bool applyRecommendation (const apex::desktop::FeedbackData& feedback)
    {
        if (! autoAdapt.getToggleState()) return false;
        int preset = 0, target = 0;
        if (apex::desktop::FeedbackStore::recommend (feedback, preset, target))
        {
            presets.setSelectedId (preset, juce::dontSendNotification);
            targets.setSelectedId (target, juce::dontSendNotification);
            status.setText ("Applied your highest-rated settings from local feedback. You can change them.", juce::dontSendNotification);
            return true;
        }
        return false;
    }

    void configureLocalAiToggle()
    {
        if (! localAi.getToggleState())
        {
            localAiSettings.enabled = false;
            const auto saved = localAiSettings.save();
            status.setText (saved.wasOk() ? "Local AI is off. Feedback uses the built-in local planner."
                                         : saved.getErrorMessage(), juce::dontSendNotification);
            return;
        }
        if (localAiSettings.configured())
        {
            localAiSettings.enabled = true;
            const auto saved = localAiSettings.save();
            status.setText (saved.wasOk()
                ? "Local AI on: " + localAiSettings.model.getFileName()
                             + " via " + localAiSettings.llamaCli.getFileName()
                : saved.getErrorMessage(), juce::dontSendNotification);
            return;
        }
        chooseLocalAiBinary();
    }

    void chooseLocalAiBinary()
    {
        juce::Component::SafePointer<MasteringView> safe (this);
        const auto startDir = localAiSettings.llamaCli != juce::File()
            ? localAiSettings.llamaCli
            : juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory();
        chooser = std::make_unique<juce::FileChooser> ("Choose the llama.cpp llama-cli executable", startDir, juce::String());
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safe] (const juce::FileChooser& fc) {
                if (safe == nullptr) return;
                const auto selected = fc.getResult();
                if (selected == juce::File())
                {
                    safe->localAi.setToggleState (false, juce::dontSendNotification);
                    safe->status.setText ("Local AI setup cancelled.", juce::dontSendNotification);
                    return;
                }
                safe->localAiSettings.llamaCli = selected;
                safe->chooseLocalAiModel();
            });
    }

    void chooseLocalAiModel()
    {
        juce::Component::SafePointer<MasteringView> safe (this);
        chooser = std::make_unique<juce::FileChooser> ("Choose a GGUF model file", localAiSettings.model, "*.gguf");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safe] (const juce::FileChooser& fc) {
                if (safe == nullptr) return;
                const auto selected = fc.getResult();
                if (selected == juce::File() || ! selected.hasFileExtension (".gguf"))
                {
                    safe->localAi.setToggleState (false, juce::dontSendNotification);
                    safe->status.setText (selected == juce::File()
                        ? "Local AI setup cancelled."
                        : "Local AI setup needs a .gguf model file; setup was cancelled.", juce::dontSendNotification);
                    return;
                }
                safe->localAiSettings.model = selected;
                safe->localAiSettings.enabled = true;
                const auto saved = safe->localAiSettings.save();
                if (saved.failed())
                {
                    safe->localAi.setToggleState (false, juce::dontSendNotification);
                    safe->alert ("Local AI not saved", saved.getErrorMessage());
                    return;
                }
                safe->localAi.setToggleState (true, juce::dontSendNotification);
                safe->status.setText ("Local AI on: " + selected.getFileName() + " via "
                    + safe->localAiSettings.llamaCli.getFileName(), juce::dontSendNotification);
            });
    }

    void launchLocalAiRevision (const juce::String& text)
    {
        if (busy) return;
        if (! localAiSettings.configured())
        {
            localAi.setToggleState (false, juce::dontSendNotification);
            alert ("Local AI not configured", "Choose a llama-cli executable and a GGUF model file first.");
            return;
        }
        busy = true;
        setControlsEnabled (false);
        status.setText ("Local AI is reading your feedback on this computer…", juce::dontSendNotification);
        juce::Component::SafePointer<MasteringView> safe (this);
        const auto settings = localAiSettings;
        const auto report = lastReport;
        const int generation = ++aiGeneration;
        aiWorker = std::make_unique<LocalAiThread> ([safe, generation, settings, text, report] {
            apex::desktop::ChildProcessLocalAi process;
            auto outcome = apex::desktop::runLocalAiInterpretation (settings, text, report, process);
            juce::MessageManager::callAsync ([safe, generation, outcome = std::move (outcome)]() mutable {
                if (safe == nullptr || safe->aiGeneration != generation) return;
                safe->aiWorker.reset();
                safe->busy = false;
                safe->applyLocalAiOutcome (std::move (outcome));
            });
        });
        if (! aiWorker->startThread())
        {
            aiWorker.reset();
            busy = false;
            setControlsEnabled (true);
            alert ("Local AI unavailable", "The local AI task could not start.");
        }
    }

    void applyLocalAiOutcome (apex::desktop::LocalAiOutcome outcome)
    {
        if (! outcome.ok)
        {
            rating.setSelectedId (0, juce::dontSendNotification);
            status.setText ("Feedback saved, but the local AI made no change: " + outcome.error,
                            juce::dontSendNotification);
            report.setText (outcome.error + "\n\n" + summary);
            setControlsEnabled (true);
            return;
        }
        const auto& plan = outcome.revision;
        if (! plan.changed)
        {
            rating.setSelectedId (0, juce::dontSendNotification);
            status.setText ("Feedback saved. The local AI found no applicable change.", juce::dontSendNotification);
            report.setText (plan.message + "\n\n" + summary);
            setControlsEnabled (true);
            return;
        }
        const auto preset = lastReport.getProperty ("preset", "").toString();
        if (preset.isEmpty())
        {
            rating.setSelectedId (0, juce::dontSendNotification);
            alert ("Revision unavailable", "The previous preset is missing.");
            setControlsEnabled (true);
            return;
        }
        canRate = false;
        launchMastering (preset, plan.target, plan.overrides,
                         "Local AI feedback revision (whole mix):\n" + plan.message, usedPreset, usedTarget, true);
    }

    void recordFeedback()
    {
        if (! canRate || busy) return;
        const auto text = feedbackDescription.getText().trim();
        const auto result = feedbackStore.record ({ usedPreset, usedTarget, rating.getSelectedId(), 1, text, ! previewCustomized });
        if (result.failed()) { alert ("Feedback not saved", result.getErrorMessage()); return; }
        if (text.isEmpty())
        {
            canRate = false;
            updateFeedbackControls();
            apex::desktop::FeedbackData feedback;
            const bool recommended = feedbackStore.load (feedback).wasOk() && applyRecommendation (feedback);
            status.setText (recommended ? "Rating saved. Suggested settings are shown above for the next preview."
                                        : "Rating saved locally. Your current preview is unchanged.", juce::dontSendNotification);
            return;
        }
        if (localAi.getToggleState())
        {
            launchLocalAiRevision (text);
            return;
        }
        const auto plan = apex::desktop::planFeedbackRevision (text, lastReport);
        if (! plan.supported || ! plan.changed)
        {
            // Keep the field editable so the user can clarify without losing their preview.
            rating.setSelectedId (0, juce::dontSendNotification);
            status.setText ("Feedback saved, but no revision was made. See the explanation below.", juce::dontSendNotification);
            report.setText (plan.message + "\n\n" + summary);
            return;
        }
        const auto preset = lastReport.getProperty ("preset", "").toString();
        if (preset.isEmpty()) { alert ("Revision unavailable", "The previous preset is missing."); return; }
        canRate = false;
        launchMastering (preset, plan.target, plan.overrides, plan.message, usedPreset, usedTarget, true);
    }

    void confirmClearFeedback()
    {
        juce::Component::SafePointer<MasteringView> safe (this);
        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Clear local feedback?",
            "This removes all saved ratings and written notes from this computer. Your songs and summaries are not deleted.",
            "Clear feedback", "Cancel", nullptr, juce::ModalCallbackFunction::create ([safe] (int choice) {
                // showOkCancelBox returns 1 only for OK; Cancel, Escape and close return 0.
                if (safe == nullptr || choice != 1) return;
                const auto result = safe->feedbackStore.clear (safe->autoAdapt.getToggleState());
                if (result.failed()) safe->alert ("Feedback not cleared", result.getErrorMessage());
                else safe->status.setText ("Local feedback cleared. No previously learned preference will be used.", juce::dontSendNotification);
            }));
    }

    juce::Label inputTitle, presetTitle, targetTitle, status, intro, inputPath, feedbackTitle;
    juce::TextButton chooseInput { "Choose song" }, start { "CREATE PREVIEW" };
    juce::TextButton playPreview { "Play" }, stopPreview { "Stop" }, approve { "Approve and save..." };
    juce::ComboBox presets, targets, rating;
    juce::ToggleButton autoAdapt { "Use local rating and written preferences for future previews" };
    juce::ToggleButton localAi { "Use local AI (llama.cpp)" };
    apex::desktop::LocalAiSettings localAiSettings;
    std::unique_ptr<LocalAiThread> aiWorker;
    int aiGeneration = 0;
    juce::TextButton saveFeedback { "Save feedback" }, clearFeedback { "Clear feedback" };
    apex::desktop::FeedbackStore feedbackStore { apex::desktop::FeedbackStore::defaultFile() };
    juce::TextEditor report, feedbackDescription;
    apex::desktop::PreviewFiles previewFiles;
    apex::desktop::PreviewPlayer previewPlayer;
    juce::File input, output, preview, jobOutput;
    juce::String summary, jobRevision;
    juce::var lastReport;
    std::unique_ptr<juce::FileChooser> chooser;
    std::unique_ptr<JobThread> worker;
    bool busy = false, canRate = false, previewPlayable = false, checksPassed = false;
    bool previewExported = false, previewListened = false;
    bool previewCustomized = false, jobCustomized = false;
    int usedPreset = 0, usedTarget = 0, jobPreset = 0, jobTarget = 0;
};

class MainWindow final : public juce::DocumentWindow
{
public:
    MainWindow() : DocumentWindow ("Apex Master", juce::Colour (background), juce::DocumentWindow::allButtons)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (new MasteringView(), true);
        centreWithSize (getWidth(), getHeight());
        setResizable (false, false);
        setVisible (true);
    }

    bool isBusy() const { return static_cast<MasteringView*> (getContentComponent())->isBusy(); }
    bool hasUnsavedPreview() const { return static_cast<MasteringView*> (getContentComponent())->hasUnsavedPreview(); }
    void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
};

class DesktopApp final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return "Apex Master Desktop"; }
    const juce::String getApplicationVersion() override { return "1.0.0"; }
    bool moreThanOneInstanceAllowed() override { return true; }
    void initialise (const juce::String& commandLine) override
    {
        window = std::make_unique<MainWindow>();
        if (commandLine.trim() == "--smoke-test")
        {
            const auto engine = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getSiblingFile (
               #if JUCE_WINDOWS
                "apex-master-cli.exe"
               #else
                "apex-master-cli"
               #endif
            );
            if (! engine.existsAsFile()) setApplicationReturnValue (1);
            juce::MessageManager::callAsync ([this] { quit(); });
        }
    }
    void shutdown() override { window.reset(); }
    void systemRequestedQuit() override
    {
        if (window != nullptr && window->isBusy())
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Mastering in progress",
                                                   "Please wait until your song has finished processing before closing the app.");
            return;
        }
        if (window != nullptr && window->hasUnsavedPreview())
        {
            juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Discard preview?",
                "Your preview has not been saved. Closing the app removes its temporary file.",
                "Discard and close", "Cancel", nullptr, juce::ModalCallbackFunction::create ([] (int choice) {
                    if (choice == 1) juce::JUCEApplication::getInstance()->quit();
                }));
            return;
        }
        quit();
    }
    void anotherInstanceStarted (const juce::String&) override {}
private:
    std::unique_ptr<MainWindow> window;
};
} // namespace

START_JUCE_APPLICATION (DesktopApp)
