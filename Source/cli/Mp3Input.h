#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include <cstdint>
#include <atomic>

// Decode to actual samples, not a duration estimated from the MP3's bitrate.
// On failure, do not use the returned buffer or write a master.
bool readMp3 (const juce::File& file, juce::AudioBuffer<float>& audio,
              double& sampleRate, juce::String& error, std::uint64_t maxFrames = 0, const std::atomic<bool>* cancel = nullptr);
