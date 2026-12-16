#include "../Source/engine/MemoryEstimate.h"
#include <cstdio>
#include <cstdlib>
#include <limits>

static void require (bool ok, const char* message)
{
    if (! ok) { std::fprintf (stderr, "FAIL: %s\n", message); std::exit (1); }
}

int main()
{
    const auto threeMinutes = apex::engine::estimateAudioBufferBytes (48000ULL * 180, 2, 0);
    require (threeMinutes.valid && threeMinutes.audioBufferBytes == 276480000, "stereo buffer estimate");
    const auto mono = apex::engine::estimateAudioBufferBytes (1000, 1, 256);
    require (mono.valid && mono.audioBufferBytes == 17024, "mono/latency estimate");
    require (! apex::engine::estimateAudioBufferBytes (0, 2, 0).valid, "empty input");
    require (! apex::engine::estimateAudioBufferBytes (100, 0, 0).valid, "zero channels");
    require (! apex::engine::estimateAudioBufferBytes (100, 3, 0).valid, "unsupported channels");
    constexpr auto max = std::numeric_limits<std::uint64_t>::max();
    require (! apex::engine::estimateAudioBufferBytes (max, 2, 0).valid, "sample overflow");
    require (! apex::engine::estimateAudioBufferBytes (100, 2, max).valid, "latency overflow");
    require (! apex::engine::estimateAudioBufferBytes (max / 8, 2, 0).valid, "byte overflow");
    std::puts ("Audio buffer memory estimate tests passed");
}
