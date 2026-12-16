#pragma once

// Audio-only routines shared by the desktop CLI and future in-process clients.
// File I/O, validation, reports and lifecycle are intentionally separate.
#include <juce_audio_basics/juce_audio_basics.h>
#include <cstdint>
#include "ProcessingControl.h"
#include "../dsp/MasterChain.h"
#include "../dsp/LoudnessMeter.h"

namespace apex::engine
{
struct Measurement { float integrated, shortMax, truePeak, lra, samplePeak; };

inline Measurement measure (const juce::AudioBuffer<float>& b, double fs,
                            const std::atomic<bool>* cancel = nullptr)
{
    checkCancelled (cancel);
    apex::LoudnessMeter m;
    m.prepare (fs, b.getNumChannels());
    float sp = 0;
    constexpr int block = 8192;
    for (int off = 0; off < b.getNumSamples();)
    {
        checkCancelled (cancel);
        const int count = std::min (block, b.getNumSamples() - off);
        const float* ptr[2] {};
        for (int c = 0; c < b.getNumChannels(); ++c)
        {
            if (c < 2) ptr[c] = b.getReadPointer (c, off);
            sp = std::max (sp, b.getMagnitude (c, off, count));
        }
        m.process (ptr, std::min (2, b.getNumChannels()), count);
        off += count;
    }
    m.finishTruePeak();
    return { m.getIntegrated(), m.getShortTermMax(), m.getTruePeakDb(), m.getLRA(), (float) apex::gainToDb (sp) };
}

inline juce::AudioBuffer<float> render (const juce::AudioBuffer<float>& in, double fs, const apex::ChainParams& p,
                                         const std::atomic<bool>* cancel = nullptr)
{
    checkCancelled (cancel);
    const int nCh = in.getNumChannels(), n = in.getNumSamples(), block = 1024;
    apex::MasterChain chain;
    chain.prepare (fs, block, nCh);
    chain.setParams (p);
    chain.reset();
    const int lat = chain.getLatency();
    // Process in the same 1024-sample blocks as MasterChain's original full-buffer
    // call, but do not allocate a second full-length, latency-padded work buffer.
    // Feed zeroes after the input so delayed tail samples are retained.
    juce::AudioBuffer<float> work (nCh, block);
    juce::AudioBuffer<float> out (nCh, n);
    const auto total = static_cast<std::int64_t> (n) + lat;
    for (std::int64_t off = 0; off < total; off += block)
    {
        checkCancelled (cancel);
        const int len = static_cast<int> (std::min<std::int64_t> (block, total - off));
        work.clear();
        if (off < n)
        {
            const int available = static_cast<int> (std::min<std::int64_t> (len, n - off));
            for (int c = 0; c < nCh; ++c) work.copyFrom (c, 0, in, c, static_cast<int> (off), available);
        }
        chain.process (work.getArrayOfWritePointers(), nCh, len);
        const auto start = std::max<std::int64_t> (off, lat);
        const auto end = std::min<std::int64_t> (off + len, total);
        if (end > start)
            for (int c = 0; c < nCh; ++c)
                out.copyFrom (c, static_cast<int> (start - lat), work, c,
                              static_cast<int> (start - off), static_cast<int> (end - start));
    }
    return out;
}

} // namespace apex::engine
