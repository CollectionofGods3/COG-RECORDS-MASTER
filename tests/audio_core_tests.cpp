#include "../Source/engine/AudioCore.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

static void require (bool condition, const char* why)
{
    if (! condition) { std::fprintf (stderr, "FAIL: %s\n", why); std::exit (1); }
}

// Reference the original padded-buffer implementation to catch latency and
// block-boundary regressions in the lower-memory renderer.
static juce::AudioBuffer<float> paddedReference (const juce::AudioBuffer<float>& input,
                                                  double rate, const apex::ChainParams& params)
{
    const int channels = input.getNumChannels(), length = input.getNumSamples();
    apex::MasterChain chain;
    chain.prepare (rate, 1024, channels);
    chain.setParams (params);
    chain.reset();
    const int latency = chain.getLatency();
    juce::AudioBuffer<float> padded (channels, length + latency);
    padded.clear();
    for (int c = 0; c < channels; ++c) padded.copyFrom (c, 0, input, c, 0, length);
    chain.process (padded.getArrayOfWritePointers(), channels, padded.getNumSamples());
    juce::AudioBuffer<float> result (channels, length);
    for (int c = 0; c < channels; ++c) result.copyFrom (c, 0, padded, c, latency, length);
    return result;
}

int main()
{
    constexpr int length = 48000;
    constexpr double rate = 48000.0, pi = 3.14159265358979323846;
    juce::AudioBuffer<float> input (2, length);
    for (int i = 0; i < length; ++i)
    {
        input.setSample (0, i, float (.1 * std::sin (2 * pi * 440 * i / rate)));
        input.setSample (1, i, float (.1 * std::sin (2 * pi * 660 * i / rate)));
    }
    const auto original = input;
    const auto before = apex::engine::measure (input, rate);
    require (std::isfinite (before.integrated) && before.integrated > -70, "measurement unavailable");
    const auto result = apex::engine::render (input, rate, apex::getPresets()[0].p);
    const auto repeat = apex::engine::render (input, rate, apex::getPresets()[0].p);
    require (result.getNumChannels() == 2 && result.getNumSamples() == length, "incorrect render dimensions");
    double change = 0;
    for (int c = 0; c < 2; ++c)
        for (int i = 0; i < length; ++i)
        {
            const auto sample = result.getSample (c, i);
            require (std::isfinite (sample), "non-finite render");
            require (sample == repeat.getSample (c, i), "render is not repeatable");
            require (input.getSample (c, i) == original.getSample (c, i), "input changed");
            change += std::abs (double (sample) - input.getSample (c, i));
        }
    require (change > .1, "render unexpectedly identical to input");
    const auto after = apex::engine::measure (result, rate);
    require (std::isfinite (after.integrated) && std::isfinite (after.truePeak), "invalid output measurement");
    // Exercise partial blocks, latency tails, mono/stereo and both saturated and
    // transparent chains; compare every float against the original renderer.
    for (const auto lengthToCheck : { 1, 17, 1023, 1024, 1025, 2048, 4097, 12000 })
        for (const auto channels : { 1, 2 })
            for (const auto preset : { 0, 1, 5 })
                for (const auto sampleRate : { 44100.0, 48000.0, 96000.0 })
                {
                    juce::AudioBuffer<float> fixture (channels, lengthToCheck);
                    for (int c = 0; c < channels; ++c)
                        for (int i = 0; i < lengthToCheck; ++i)
                            fixture.setSample (c, i, float (.3 * std::sin ((i + c * 11) * .071)));
                    const auto& settings = apex::getPresets()[static_cast<size_t> (preset)].p;
                    const auto expected = paddedReference (fixture, sampleRate, settings);
                    const auto actual = apex::engine::render (fixture, sampleRate, settings);
                    for (int c = 0; c < channels; ++c)
                        for (int i = 0; i < lengthToCheck; ++i)
                            require (actual.getSample (c, i) == expected.getSample (c, i),
                                     "block renderer differs from padded reference");
                }
    std::puts ("Shared audio core render and measurement passed");
}
