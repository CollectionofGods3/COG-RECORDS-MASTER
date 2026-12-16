#include "Mp3Input.h"
#include "../engine/ProcessingControl.h"
#include <array>
#include <limits>
#include <vector>

#define MINIMP3_ONLY_MP3
#define MINIMP3_FLOAT_OUTPUT
#define MINIMP3_NO_STDIO
#define MINIMP3_IMPLEMENTATION
#include "../../third_party/minimp3/minimp3_ex.h"

namespace
{
size_t readFromFile (void* destination, size_t bytes, void* context)
{
    auto& stream = *static_cast<juce::FileInputStream*> (context);
    const auto count = stream.read (destination, static_cast<int> (bytes));
    // A return greater than requested tells minimp3 that an I/O error occurred.
    if (count < 0 || stream.getStatus().failed()) return bytes + 1;
    return static_cast<size_t> (count);
}

int seekInFile (uint64_t position, void* context)
{
    if (position > static_cast<uint64_t> (std::numeric_limits<juce::int64>::max())) return 1;
    return static_cast<juce::FileInputStream*> (context)->setPosition (static_cast<juce::int64> (position)) ? 0 : 1;
}
}

bool readMp3 (const juce::File& file, juce::AudioBuffer<float>& audio,
              double& sampleRate, juce::String& error, std::uint64_t maxFrames, const std::atomic<bool>* cancel)
{
    auto stream = file.createInputStream();
    if (stream == nullptr || stream->failedToOpen())
    {
        error = "Cannot open MP3. Check that the file is available on this computer.";
        return false;
    }

    mp3dec_io_t io { readFromFile, stream.get(), seekInFile, stream.get() };
    mp3dec_ex_t decoder {};
    if (mp3dec_ex_open_cb (&decoder, &io, MP3D_DO_NOT_SCAN) != 0)
    {
        error = "Could not open the MP3 for decoding.";
        return false;
    }
    struct Close { mp3dec_ex_t& decoder; ~Close() { mp3dec_ex_close (&decoder); } } close { decoder };
    const int channels = decoder.info.channels;
    sampleRate = decoder.info.hz;
    if ((channels != 1 && channels != 2) || sampleRate < 8000 || sampleRate > 384000 || decoder.info.layer != 3)
    {
        error = "MP3 must contain valid mono or stereo audio at 8-384 kHz.";
        return false;
    }

    std::vector<float> samples;
    std::array<float, 16384> chunk {};
    const uint64_t maxSamples = static_cast<uint64_t> (std::numeric_limits<int>::max() - 100000)
                                * static_cast<uint64_t> (channels);
    try
    {
        for (;;)
        {
            apex::engine::checkCancelled (cancel);
            const auto count = mp3dec_ex_read (&decoder, chunk.data(), chunk.size());
            if (count > maxSamples - samples.size())
            {
                error = "MP3 is too long to process.";
                return false;
            }
            // Check the decoded count, not a bitrate/Xing duration estimate.
            // Division avoids overflowing maxFrames * channels.
            const auto nextSamples = static_cast<std::uint64_t> (samples.size()) + count;
            if (maxFrames != 0 && (nextSamples / static_cast<unsigned> (channels) > maxFrames
                || (nextSamples / static_cast<unsigned> (channels) == maxFrames
                    && nextSamples % static_cast<unsigned> (channels) != 0)))
            {
                error = "Input exceeds the configured audio length limit.";
                return false;
            }
            samples.insert (samples.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t> (count));
            if (count < chunk.size()) break;
        }
        if (decoder.last_error != 0 || stream->getStatus().failed()
            || (decoder.detected_samples != 0 && samples.size() < decoder.detected_samples))
        {
            error = "Could not decode the complete MP3. Check that it is fully downloaded and not damaged.";
            return false;
        }
        if (samples.empty() || samples.size() % static_cast<size_t> (channels) != 0)
        {
            error = "MP3 does not contain readable audio.";
            return false;
        }
        const auto frames = static_cast<int> (samples.size() / static_cast<size_t> (channels));
        audio.setSize (channels, frames);
        for (int c = 0; c < channels; ++c)
        {
            auto* destination = audio.getWritePointer (c);
            for (int i = 0; i < frames; ++i)
            {
                if ((i & 8191) == 0) apex::engine::checkCancelled (cancel);
                destination[i] = samples[static_cast<size_t> (i) * static_cast<size_t> (channels) + static_cast<size_t> (c)];
            }
        }
    }
    catch (const std::bad_alloc&)
    {
        error = "Not enough memory to decode this MP3.";
        return false;
    }
    return true;
}
