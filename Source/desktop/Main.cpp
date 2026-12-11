#include <juce_gui_extra/juce_gui_extra.h>
#include "MasteringJob.h"

namespace
{
constexpr auto background = 0xff11151c;
constexpr auto accent = 0xffe8b04a;

class JobThread final : public juce::Thread
{
public:
    using Callback = std::function<void (apex::desktop::JobResult)>;

    JobThread (juce::File engineIn, juce::File inputIn, juce::File outputIn,
               juce::String presetIn, juce::String targetIn, Callback callbackIn)
        : Thread ("Master song"), engine (std::move (engineIn)), input (std::move (inputIn)),
          output (std::move (outputIn)), preset (std::move (presetIn)), target (std::move (targetIn)),
          callback (std::move (callbackIn)) {}

    ~JobThread() override { waitForThreadToExit (-1); }

    void run() override
    {
        auto result = apex::desktop::runMastering (engine, input, output, preset, target);
        juce::MessageManager::callAsync ([cb = callback, r = std::move (result)]() mutable { cb (std::move (r)); });
    }

private:
    juce::File engine, input, output;
    juce::String preset, target;
    Callback callback;
};

class MasteringView final : public juce::Component
{
public:
    MasteringView()
    {
        setOpaque (true);
        for (auto* l : { &inputTitle, &outputTitle, &presetTitle, &targetTitle, &status, &intro, &inputPath, &outputPath })
        {
            addAndMakeVisible (*l);
            l->setColour (juce::Label::textColourId, juce::Colour (0xffe8ecf2));
        }
        inputTitle.setText ("1   CHOOSE YOUR SONG", juce::dontSendNotification);
        outputTitle.setText ("2   CHOOSE WHERE TO SAVE", juce::dontSendNotification);
        presetTitle.setText ("SOUND", juce::dontSendNotification);
        targetTitle.setText ("LOUDNESS REFERENCE", juce::dontSendNotification);
        intro.setText ("Master a finished mono or stereo mix on your computer. Your audio stays here.", juce::dontSendNotification);
        status.setText ("Choose a song to begin. Output is a 24-bit WAV.", juce::dontSendNotification);
        inputPath.setText ("No song selected", juce::dontSendNotification);
        outputPath.setText ("Choose a song to suggest a save location", juce::dontSendNotification);
        for (auto* l : { &inputTitle, &outputTitle, &presetTitle, &targetTitle })
        {
            l->setColour (juce::Label::textColourId, juce::Colour (accent));
            l->setFont (juce::FontOptions (13.0f, juce::Font::bold));
        }
        for (auto* l : { &inputPath, &outputPath, &intro })
            l->setColour (juce::Label::textColourId, juce::Colour (0xffa7b2c2));

        addAndMakeVisible (chooseInput);
        addAndMakeVisible (chooseOutput);
        addAndMakeVisible (start);
        chooseInput.onClick = [this] { selectInput(); };
        chooseOutput.onClick = [this] { selectOutput(); };
        start.onClick = [this] { startMastering(); };
        start.setColour (juce::TextButton::buttonColourId, juce::Colour (accent));
        start.setColour (juce::TextButton::textColourOffId, juce::Colour (background));
        start.setEnabled (false);
        chooseOutput.setEnabled (false);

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
        setSize (760, 650);
    }

    bool isBusy() const { return busy; }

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
        outputTitle.setBounds (area.removeFromTop (22));
        row = area.removeFromTop (38);
        chooseOutput.setBounds (row.removeFromRight (140));
        outputPath.setBounds (row.withTrimmedRight (8));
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
        area.removeFromTop (10);
        status.setBounds (area.removeFromTop (32));
        area.removeFromTop (8);
        report.setBounds (area);
    }

private:
    void alert (const juce::String& title, const juce::String& message)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, title, message);
    }

    void selectInput()
    {
        chooser = std::make_unique<juce::FileChooser> ("Choose your finished mix", juce::File(), "*.wav;*.aif;*.aiff;*.flac;*.mp3");
        juce::Component::SafePointer<MasteringView> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safe] (const juce::FileChooser& fc) {
                if (safe == nullptr) return;
                const auto selected = fc.getResult();
                if (! selected.existsAsFile()) return;
                safe->input = selected;
                safe->output = selected.getSiblingFile (selected.getFileNameWithoutExtension() + "_master.wav").getNonexistentSibling();
                safe->inputPath.setText (selected.getFullPathName(), juce::dontSendNotification);
                safe->outputPath.setText (safe->output.getFullPathName(), juce::dontSendNotification);
                safe->status.setText ("Ready. Check the sound and loudness reference, then master your song.", juce::dontSendNotification);
                safe->start.setEnabled (true);
                safe->chooseOutput.setEnabled (true);
            });
    }

    void selectOutput()
    {
        chooser = std::make_unique<juce::FileChooser> ("Save your mastered WAV", output, "*.wav");
        juce::Component::SafePointer<MasteringView> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
            [safe] (const juce::FileChooser& fc) {
                if (safe == nullptr) return;
                auto selected = fc.getResult();
                if (selected == juce::File()) return;
                if (! selected.hasFileExtension ("wav")) selected = selected.withFileExtension ("wav");
                safe->output = selected;
                safe->outputPath.setText (selected.getFullPathName(), juce::dontSendNotification);
            });
    }

    void setControlsEnabled (bool enabled)
    {
        juce::Component* controls[] { &chooseInput, &chooseOutput, &start, &presets, &targets };
        for (auto* c : controls) c->setEnabled (enabled);
    }

    void startMastering()
    {
        if (busy || ! input.existsAsFile()) return;
        // Never replace an existing file from the simple desktop workflow.
        if (output.exists() || output.isSymbolicLink())
        {
            alert ("Choose a new filename", "That output already exists. Choose a new WAV filename to protect existing files.");
            return;
        }
        if (! output.getParentDirectory().isDirectory())
        {
            alert ("Choose a save location", "The output folder does not exist. Choose an existing folder.");
            return;
        }

        auto engine = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getSiblingFile (
           #if JUCE_WINDOWS
            "apex-master-cli.exe"
           #else
            "apex-master-cli"
           #endif
        );
        static const char* targetValues[] = { "-14", "-16", "-11", "-9", "-23" };
        const int idx = juce::jlimit (0, 4, targets.getSelectedItemIndex());
        busy = true;
        setControlsEnabled (false);
        status.setText ("Mastering... please keep this window open. Long songs can take several minutes.", juce::dontSendNotification);
        report.setText ("Processing your song locally. Please wait.");
        juce::Component::SafePointer<MasteringView> safe (this);
        worker = std::make_unique<JobThread> (engine, input, output, presets.getText(), targetValues[idx],
            [safe] (apex::desktop::JobResult result) {
                if (safe != nullptr) safe->finishMastering (std::move (result));
            });
        if (! worker->startThread())
        {
            worker.reset();
            busy = false;
            setControlsEnabled (true);
            status.setText ("Could not start the background task. Please try again.", juce::dontSendNotification);
        }
    }

    void finishMastering (apex::desktop::JobResult result)
    {
        worker.reset();
        busy = false;
        setControlsEnabled (true);
        const bool saved = result.started && result.output.contains ("Distribution check") && output.existsAsFile();
        if (! result.started)
            status.setText ("Could not start mastering. See the report below.", juce::dontSendNotification);
        else if (result.exitCode == 0 && saved)
            status.setText ("Master saved. Listen to it and check it before release.", juce::dontSendNotification);
        else if ((result.exitCode == 3 || result.exitCode == 4) && saved)
            status.setText ("Saved, but automatic checks FAILED. Review the report before using it.", juce::dontSendNotification);
        else
            status.setText ("Mastering failed. Your original song was not changed.", juce::dontSendNotification);
        report.setText ((saved ? "Output: " + output.getFullPathName() + "\n\n" : juce::String()) + result.output);
    }

    juce::Label inputTitle, outputTitle, presetTitle, targetTitle, status, intro, inputPath, outputPath;
    juce::TextButton chooseInput { "Choose song" }, chooseOutput { "Save as..." }, start { "MASTER MY SONG" };
    juce::ComboBox presets, targets;
    juce::TextEditor report;
    juce::File input, output;
    std::unique_ptr<juce::FileChooser> chooser;
    std::unique_ptr<JobThread> worker;
    bool busy = false;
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
        quit();
    }
    void anotherInstanceStarted (const juce::String&) override {}
private:
    std::unique_ptr<MainWindow> window;
};
} // namespace

START_JUCE_APPLICATION (DesktopApp)
