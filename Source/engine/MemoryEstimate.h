#pragma once
#include <cstdint>
#include <limits>

namespace apex::engine
{
// Planning estimate: four full-length float buffers plus latency padding.
// The renderer now uses a small work block and releases each previous pass before
// allocating the next; four buffers no longer describes its actual allocation.
// This intentionally generous arithmetic is only a rough planning reference.
// This is NOT a total or guaranteed upper bound: decoding, format libraries,
// allocator overhead, models, OS memory, and other buffers are excluded.
// Mobile clients must measure real peak memory, reserve headroom, and handle
// allocation failure. This helper does not enforce a device memory limit.
struct MemoryEstimate
{
    bool valid = false;
    std::uint64_t audioBufferBytes = 0;
};

inline MemoryEstimate estimateAudioBufferBytes (std::uint64_t samples, unsigned channels,
                                                 std::uint64_t latencySamples)
{
    constexpr auto max = std::numeric_limits<std::uint64_t>::max();
    constexpr std::uint64_t bytesPerFloat = 4;
    if (samples == 0 || channels == 0 || channels > 2) return {};
    if (samples > (max - latencySamples) / 4) return {};
    const auto totalSamples = 4 * samples + latencySamples;
    const auto bytesPerFrame = bytesPerFloat * channels;
    if (totalSamples > max / bytesPerFrame) return {};
    return { true, totalSamples * bytesPerFrame };
}
} // namespace apex::engine
