#include "../Source/mobile/ExportCopy.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <vector>

static void require (bool ok, const char* message)
{
    if (! ok) { std::fprintf (stderr, "FAIL: %s\n", message); std::exit (1); }
}

class FakeDestination final : public apex::mobile::ExportDestination
{
public:
    bool write (const void* source, int size) override
    {
        if (failWrite) return false;
        const auto* data = static_cast<const char*> (source);
        bytes.insert (bytes.end(), data, data + size);
        return true;
    }
    bool finishWriting() override { wroteClose = true; return ! failClose; }
    bool beginReading() override
    {
        if (failOpen) return false;
        if (corrupt && ! bytes.empty()) bytes[0] ^= 1;
        if (truncate && ! bytes.empty()) bytes.pop_back();
        if (append) bytes.push_back ('!');
        return true;
    }
    int read (void* out, int max) override
    {
        if (failRead) return -2;
        if (position == bytes.size()) return -1;
        const auto count = std::min<size_t> ({ bytes.size() - position, static_cast<size_t> (max), 17 });
        std::copy_n (bytes.data() + position, count, static_cast<char*> (out));
        position += count;
        return static_cast<int> (count);
    }
    bool finishReading() override { readClose = true; return ! failReadClose; }
    bool failWrite = false, failClose = false, failOpen = false, failRead = false, failReadClose = false;
    bool corrupt = false, truncate = false, append = false, wroteClose = false, readClose = false;
    size_t position = 0;
    std::vector<char> bytes;
};

int main()
{
    const auto root = juce::File::getSpecialLocation (juce::File::tempDirectory)
        .getNonexistentChildFile ("apex-export-test", {}, false);
    require (root.createDirectory().wasOk(), "create temporary directory");
    struct Cleanup { juce::File root; ~Cleanup() { root.deleteRecursively(); } } cleanup { root };
    const auto preview = root.getChildFile ("preview.wav");
    juce::MemoryBlock fixture (131173);
    for (size_t i = 0; i < fixture.getSize(); ++i) static_cast<unsigned char*> (fixture.getData())[i] = static_cast<unsigned char> (i % 251);
    require (preview.replaceWithData (fixture.getData(), fixture.getSize()), "write fixture");
    FakeDestination success;
    require (apex::mobile::copyApprovedPreview (preview, success).verified && success.wroteClose && success.readClose,
             "successful short-read verification");
    require (success.bytes.size() == fixture.getSize() && std::memcmp (success.bytes.data(), fixture.getData(), fixture.getSize()) == 0,
             "export bytes differ");
    for (int failure = 0; failure < 8; ++failure)
    {
        FakeDestination d;
        d.failWrite = failure == 0; d.failClose = failure == 1; d.failOpen = failure == 2;
        d.failRead = failure == 3; d.failReadClose = failure == 4; d.corrupt = failure == 5;
        d.truncate = failure == 6; d.append = failure == 7;
        require (! apex::mobile::copyApprovedPreview (preview, d).verified && d.wroteClose, "provider failure accepted");
    }
    std::atomic<bool> cancel { true };
    FakeDestination cancelled;
    require (! apex::mobile::copyApprovedPreview (preview, cancelled, &cancel).verified && cancelled.wroteClose,
             "cancel was ignored");
    juce::MemoryBlock after;
    require (preview.loadFileAsData (after) && after == fixture, "preview changed");
    std::puts ("Mobile export copy tests passed");
}
