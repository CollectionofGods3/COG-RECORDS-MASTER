#pragma once
#include <juce_core/juce_core.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>

namespace apex::mobile
{
// A provider destination is already created by the platform picker before this
// code runs. Implementations must surface write, flush, close, open and read
// failures; a generic JUCE OutputStream does not necessarily surface them.
class ExportDestination
{
public:
    virtual ~ExportDestination() = default;
    virtual bool write (const void*, int) = 0;
    virtual bool finishWriting() = 0;
    virtual bool beginReading() = 0;
    // Positive byte count, -1 for EOF, -2 for error. Zero is invalid.
    virtual int read (void*, int) = 0;
    virtual bool finishReading() = 0;
};

struct ExportResult
{
    bool verified = false;
    juce::String message;
};

// Called only after explicit approval and selection of a newly created provider
// document. Never deletes the destination: some providers may return an alias or
// fail without proving which document was created. On any failure, callers must
// warn that an empty or partial file may need manual removal. Re-reading confirms
// the bytes at that instant only; it cannot establish provider durability or
// protect against a dishonest or broken document provider.
inline ExportResult copyApprovedPreview (const juce::File& preview, ExportDestination& destination,
                                         const std::atomic<bool>* cancelled = nullptr)
{
    auto stopped = [&] { return cancelled != nullptr && cancelled->load(); };
    juce::FileInputStream source (preview);
    const auto size = source.getTotalLength();
    bool copied = ! source.failedToOpen() && size > 0;
    std::array<char, 65536> buffer {}, verify {};
    juce::int64 remaining = size;
    while (copied && remaining > 0)
    {
        if (stopped()) { copied = false; break; }
        const auto requested = static_cast<int> (std::min<juce::int64> (remaining, buffer.size()));
        const auto count = source.read (buffer.data(), requested);
        if (count <= 0 || count > requested || ! destination.write (buffer.data(), count)) { copied = false; break; }
        remaining -= count;
    }
    if (source.getStatus().failed()) copied = false;
    const bool closed = destination.finishWriting();
    if (! copied || ! closed || stopped())
        return { false, "Export was not completed or confirmed. A partial document may remain; check the selected location." };
    if (! source.setPosition (0) || ! destination.beginReading())
        return { false, "Export was written but could not be verified. Check the selected document before using it." };
    bool matches = true;
    remaining = size;
    while (matches && remaining > 0)
    {
        if (stopped()) { matches = false; break; }
        const auto requested = static_cast<int> (std::min<juce::int64> (remaining, buffer.size()));
        const int got = source.read (buffer.data(), requested);
        if (got <= 0 || got > requested) { matches = false; break; }
        int offset = 0;
        while (offset < got)
        {
            const auto count = destination.read (verify.data() + offset, got - offset);
            if (count <= 0 || count > got - offset) { matches = false; break; }
            offset += count;
        }
        if (matches && std::memcmp (buffer.data(), verify.data(), static_cast<size_t> (got)) != 0) matches = false;
        remaining -= got;
    }
    if (source.getStatus().failed()) matches = false;
    if (matches && destination.read (verify.data(), 1) != -1) matches = false;
    const bool readClosed = destination.finishReading();
    if (! matches || ! readClosed || stopped())
        return { false, "Export could not be verified byte-for-byte. Check or remove the selected document; the preview is retained." };
    return { true, "Approved WAV was written and read back successfully. The provider controls its long-term storage." };
}
} // namespace apex::mobile
