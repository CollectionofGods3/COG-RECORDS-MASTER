#include "../Source/PluginProcessor.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

static void require (bool condition, const char* message)
{
    if (! condition) { std::fprintf (stderr, "FAIL: %s\n", message); std::exit (1); }
}

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    ApexMasterProcessor p;
    require (p.getNumPrograms() == (int) apex::getPresets().size(), "program count");
    p.setCurrentProgram (1);
    require (p.getCurrentProgram() == 1, "preset selection");
    require (std::abs (p.apvts.getRawParameterValue ("lowGain")->load() - 1.5f) < 0.001f, "preset parameter");

    juce::MemoryBlock state;
    p.getStateInformation (state);
    ApexMasterProcessor restored;
    restored.setStateInformation (state.getData(), (int) state.getSize());
    require (std::abs (restored.apvts.getRawParameterValue ("lowGain")->load() - 1.5f) < 0.001f, "state restore");
    auto* input = restored.apvts.getParameter ("inGain");
    input->setValueNotifyingHost (input->convertTo0to1 (3.0f));
    require (std::abs (restored.apvts.getRawParameterValue ("inGain")->load() - 3.0f) < 0.001f, "automation parameter");

    restored.setCurrentProgram (0); // latency check uses the transparent, integer-delay path
    for (int channels : { 1, 2 })
    {
        auto layout = restored.getBusesLayout();
        const auto set = channels == 1 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo();
        layout.inputBuses.set (0, set);
        layout.outputBuses.set (0, set);
        require (restored.isBusesLayoutSupported (layout), "mono/stereo layout support");
        require (restored.setBusesLayout (layout), "set layout");
        restored.prepareToPlay (48000, 64);
        require (restored.getLatencySamples() > 0, "reported latency");
        // Deliberately exceed the prepared block size, then automate a parameter.
        juce::AudioBuffer<float> buffer (channels, 1024);
        buffer.clear();
        for (int c = 0; c < channels; ++c) buffer.setSample (c, 0, 0.25f);
        juce::MidiBuffer midi;
        restored.processBlock (buffer, midi);
        for (int c = 0; c < channels; ++c)
            for (int i = 0; i < restored.getLatencySamples(); ++i)
                require (std::abs (buffer.getSample (c, i)) < 1.0e-7f, "latency compensation");
        input->setValueNotifyingHost (input->convertTo0to1 (-6.0f));
        restored.processBlock (buffer, midi);
        for (int c = 0; c < channels; ++c)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                require (std::isfinite (buffer.getSample (c, i)), "finite automated output");
        restored.releaseResources();
    }
    std::puts ("Plugin processor tests passed");
}
