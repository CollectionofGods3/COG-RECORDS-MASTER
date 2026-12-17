#include "../Source/mobile/PrivateImport.h"
#include <cstdio>
#include <cstdlib>

static void require (bool value, const char* message)
{
    if (! value) { std::fprintf (stderr, "FAIL: %s\n", message); std::exit (1); }
}

// Simulates a provider that has no size metadata and may fail during a read.
class TestStream final : public juce::InputStream
{
public:
    TestStream (juce::String text, bool fail = false, juce::int64 length = -1, bool negativeEof = false)
        : data (text.toStdString()), failRead (fail), advertisedLength (length), negativeAtEof (negativeEof) {}
    juce::int64 getTotalLength() override { return advertisedLength; }
    bool isExhausted() override { return position == data.size() && ! failRead; }
    int read (void* dest, int n) override
    {
        if (position == data.size()) return (failRead || negativeAtEof) ? -1 : 0;
        const auto count = std::min (static_cast<size_t> (n), data.size() - position);
        std::memcpy (dest, data.data() + position, count); position += count;
        return static_cast<int> (count);
    }
    juce::int64 getPosition() override { return static_cast<juce::int64> (position); }
    bool setPosition (juce::int64) override { return false; }
private:
    std::string data;
    bool failRead;
    juce::int64 advertisedLength;
    bool negativeAtEof;
    size_t position = 0;
};

int main()
{
    const auto root = juce::File::getSpecialLocation (juce::File::tempDirectory)
                          .getNonexistentChildFile ("apex-import-test", {}, false);
    require (root.createDirectory().wasOk(), "test directory");
    struct Cleanup { juce::File path; ~Cleanup() { path.deleteRecursively(); } } cleanup { root };
    const auto unrelated = root.getChildFile ("untouched.txt");
    require (unrelated.replaceWithText ("untouched"), "create sentinel");
    juce::File imported, sessionDir;
    {
        apex::mobile::PrivateImport session;
        require (session.create (root).wasOk(), "create session");
        require (session.create (root).failed(), "session cannot be recreated");
        TestStream valid ("audio bytes");
        require (session.copyInput (valid, "../../song.MP3", 11, imported).wasOk(), "import unknown-length stream");
        require (imported.loadFileAsString() == "audio bytes" && imported.hasFileExtension ("mp3"), "import contents");
        sessionDir = imported.getParentDirectory();
        require (sessionDir.getParentDirectory() == root, "source name escaped session");
        require (session.newPreviewFile().getParentDirectory() == sessionDir && ! session.newPreviewFile().exists(), "preview not private");
        juce::File rejected;
        TestStream androidEof ("android content", false, -1, true);
        require (session.copyInput (androidEof, "song.mp3", 50, rejected).wasOk(), "Android-style negative EOF");
        require (rejected.deleteFile(), "remove EOF test copy");
        TestStream huge ("audio bytes");
        require (session.copyInput (huge, "song.wav", 10, rejected).failed() && rejected == juce::File(), "unknown size limit");
        TestStream tooLarge ("audio bytes", false, 1000);
        require (session.copyInput (tooLarge, "song.wav", 10, rejected).failed(), "known size limit");
        juce::File noLimit;
        TestStream unlimited ("audio bytes");
        require (session.copyInput (unlimited, "song.wav", 0, noLimit).wasOk() && noLimit.existsAsFile(),
                 "zero limit must mean unlimited");
        require (noLimit.deleteFile(), "remove unlimited test copy");
        TestStream broken ("audio bytes", true);
        require (session.copyInput (broken, "song.wav", 50, rejected).failed(), "failed provider read");
        TestStream truncated ("audio bytes", false, 12);
        require (session.copyInput (truncated, "song.wav", 50, rejected).failed(), "known truncated stream");
        TestStream extension ("audio bytes");
        require (session.copyInput (extension, "song.exe", 50, rejected).failed(), "unsupported extension");
        TestStream canceled ("audio bytes");
        std::atomic<bool> cancel { true };
        require (session.copyInput (canceled, "song.wav", 50, rejected, &cancel).failed(), "cancellation");
        TestStream empty ("");
        require (session.copyInput (empty, "song.wav", 50, rejected).failed(), "empty input");
        require (sessionDir.findChildFiles (juce::File::findFiles, false).size() == 1, "partial import left behind");
    }
    require (! sessionDir.exists() && unrelated.loadFileAsString() == "untouched", "cleanup or sentinel");
    std::puts ("Private import size, failure, cancellation and cleanup tests passed");
}
