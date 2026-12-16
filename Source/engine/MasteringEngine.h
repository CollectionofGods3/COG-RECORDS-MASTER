#pragma once
#include <juce_core/juce_core.h>
#include <cstdint>
#include <atomic>
#include <functional>

namespace apex::engine
{
// Result is owned by the caller; each run has its own independent logs. The
// engine never launches a process or uploads files. This low-level interface
// accepts CLI-style arguments, expects ordinary local paths, and writes the
// requested output; Android document URIs require a separate import/export layer.
// It is synchronous and must run off the UI thread. There is no total memory
// budget. Output paths must be private previews until approval.
struct MasteringResult
{
    int exitCode = 1;
    juce::String output, error;
    juce::var report;
};

// Optional early size guard. A frame contains one sample per channel. Zero
// leaves the existing desktop/CLI behavior unchanged. This is NOT a memory
// limit; format readers, buffers, models and the OS need additional headroom.
enum class MasteringPhase { decoding, analyzingInput, rendering, analyzingOutput, writing, verifying, publishing };
struct MasteringLimits
{
    std::uint64_t maxInputFrames = 0;
    // Optional flag and callback must outlive the synchronous call. The callback
    // runs on the processing thread, must not throw, and must not touch UI directly.
    // Cancellation is cooperative and cannot interrupt a blocked filesystem call.
    // Exit 5 means cancelled before publishing; no output was committed. Once
    // publishing starts, late cancellation does not revoke the committed file.
    const std::atomic<bool>* cancel = nullptr;
    std::function<void (MasteringPhase)> onPhase;
};
MasteringResult runMastering (const juce::StringArray& args, MasteringLimits limits = {});
} // namespace apex::engine
