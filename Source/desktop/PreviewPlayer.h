#pragma once
#include <juce_audio_utils/juce_audio_utils.h>

namespace apex::desktop
{
class PreviewPlayer
{
public:
    PreviewPlayer() { formats.registerBasicFormats(); }
    ~PreviewPlayer()
    {
        unload();
        if (deviceReady) devices.removeAudioCallback (&player);
        player.setSource (nullptr);
        devices.closeAudioDevice();
    }

    juce::Result load (const juce::File& file)
    {
        unload();
        auto* reader = formats.createReaderFor (file);
        if (reader == nullptr) return juce::Result::fail ("Could not open the preview for playback.");
        source = std::make_unique<juce::AudioFormatReaderSource> (reader, true);
        transport.setSource (source.get(), 0, nullptr, reader->sampleRate);
        if (! deviceReady)
        {
            const auto error = devices.initialiseWithDefaultDevices (0, 2);
            if (error.isNotEmpty()) { unload(); return juce::Result::fail ("Could not open an audio output: " + error); }
            player.setSource (&transport);
            devices.addAudioCallback (&player);
            deviceReady = true;
        }
        return juce::Result::ok();
    }
    void play()
    {
        if (source == nullptr) return;
        if (transport.getCurrentPosition() >= transport.getLengthInSeconds() - 0.05) transport.setPosition (0);
        transport.start();
    }
    void stop() { transport.stop(); transport.setPosition (0); }
    void unload() { transport.stop(); transport.setSource (nullptr); source.reset(); }
private:
    juce::AudioFormatManager formats;
    juce::AudioDeviceManager devices;
    juce::AudioSourcePlayer player;
    juce::AudioTransportSource transport;
    std::unique_ptr<juce::AudioFormatReaderSource> source;
    bool deviceReady = false;
};
} // namespace apex::desktop
