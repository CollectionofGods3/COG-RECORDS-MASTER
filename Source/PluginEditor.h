#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "PluginProcessor.h"

class ApexMasterEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit ApexMasterEditor (ApexMasterProcessor&);
    ~ApexMasterEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;

    struct Knob
    {
        juce::Slider slider { juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow };
        juce::Label label;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attach;
    };
    struct Section { juce::String title; std::vector<std::unique_ptr<Knob>> knobs; juce::Rectangle<int> bounds; };

    ApexMasterProcessor& proc;
    juce::LookAndFeel_V4 lnf;
    std::vector<Section> sections;
    juce::ComboBox presetBox, targetBox;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> targetAttach;
    juce::TextButton resetButton { "Reset Meter" };
    juce::Rectangle<int> meterArea;
    float mom = -70, st = -70, integ = -70, tp = -150, lra = 0, cGr = 0, lGr = 0;
};
