#pragma once
#include <juce_core/juce_core.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>

namespace apex::mobile
{
// A single app-owned private session under a trusted app-private cache root.
// Do not use a shared/external directory as the root. All created files are
// temporary and are deleted on normal destruction; a crash may leave them behind.
// The owner must stop all workers before destroying this object. This class is
// deliberately not thread-safe and cannot establish provider URI permissions.
class PrivateImport
{
public:
    PrivateImport() = default;
    PrivateImport (const PrivateImport&) = delete;
    PrivateImport& operator= (const PrivateImport&) = delete;
    ~PrivateImport() { if (owned) directory.deleteRecursively(); }

    juce::Result create (const juce::File& privateCacheRoot)
    {
        if (owned) return juce::Result::fail ("Session already exists.");
        if (! privateCacheRoot.isDirectory() || privateCacheRoot.isSymbolicLink())
            return juce::Result::fail ("Private cache directory is unavailable.");
        for (int attempt = 0; attempt < 5; ++attempt)
        {
            const auto candidate = privateCacheRoot.getChildFile ("apex-session-" + juce::Uuid().toString());
            std::error_code ec;
            if (std::filesystem::create_directory (std::filesystem::u8path (candidate.getFullPathName().toStdString()), ec))
            {
                directory = candidate;
                owned = true;
                return juce::Result::ok();
            }
            if (ec && ec != std::errc::file_exists) return juce::Result::fail ("Cannot create private session.");
        }
        return juce::Result::fail ("Cannot create unique private session.");
    }

    // Import from an already-open system-picker stream. The source is never
    // opened for writing, and sourceFileName is used ONLY to choose a supported
    // extension, never as a path. maxBytes caps the copied bytes and is
    // enforced even for streams with unknown length; zero means no size
    // limit (the product has no audio length limit). No final/output file
    // is created by import.
    // JUCE's generic InputStream cannot distinguish all provider I/O failures
    // from EOF. If a provider omits length and masks an error as EOF, complete
    // transfer cannot be guaranteed here; the caller must validate the audio.
    juce::Result copyInput (juce::InputStream& source, const juce::String& sourceFileName,
                            std::uint64_t maxBytes, juce::File& imported,
                            const std::atomic<bool>* cancel = nullptr)
    {
        imported = juce::File();
        if (! owned) return juce::Result::fail ("Private session is missing.");
        const auto extension = sourceFileName.fromLastOccurrenceOf (".", false, false).toLowerCase();
        if (extension != "mp3" && extension != "wav" && extension != "aif" && extension != "aiff" && extension != "flac")
            return juce::Result::fail ("Choose an MP3, WAV, AIFF or FLAC file.");
        const auto length = source.getTotalLength();
        if (maxBytes != 0 && length >= 0 && static_cast<std::uint64_t> (length) > maxBytes)
            return juce::Result::fail ("The selected file exceeds the import size limit.");
        const auto destination = directory.getChildFile (juce::Uuid().toString() + "." + extension);
        bool ok = false;
        juce::String error = "Could not import the complete file.";
        {
            juce::FileOutputStream output (destination);
            if (output.failedToOpen()) error = "Could not create private import file.";
            std::array<char, 65536> buffer {};
            std::uint64_t copied = 0;
            while (! output.failedToOpen())
            {
                if (cancel != nullptr && cancel->load()) { error = "Import cancelled."; break; }
                const auto count = source.read (buffer.data(), static_cast<int> (buffer.size()));
                if (count > static_cast<int> (buffer.size())) break;
                // Android content streams may report EOF as -1 (and set
                // isExhausted); file streams usually return 0 at EOF.
                if (count <= 0)
                {
                    if (source.isExhausted() && copied > 0 && (length < 0 || copied == static_cast<std::uint64_t> (length)))
                        ok = true;
                    break;
                }
                if (maxBytes != 0 && static_cast<std::uint64_t> (count) > maxBytes - copied)
                { error = "The selected file exceeds the import size limit."; break; }
                if (! output.write (buffer.data(), static_cast<size_t> (count))) break;
                copied += static_cast<std::uint64_t> (count);
            }
            output.flush();
            if (output.getStatus().failed()) ok = false;
            if (auto* fileStream = dynamic_cast<juce::FileInputStream*> (&source))
                if (fileStream->getStatus().failed()) ok = false;
            if (auto* webStream = dynamic_cast<juce::WebInputStream*> (&source))
                if (webStream->isError()) ok = false;
        }
        if (! ok) { destination.deleteFile(); return juce::Result::fail (error); }
        imported = destination;
        return juce::Result::ok();
    }

    // Fresh private preview only. Not a user-visible final export.
    juce::File newPreviewFile() const
    {
        return owned ? directory.getChildFile (juce::Uuid().toString() + ".wav") : juce::File();
    }
private:
    juce::File directory;
    bool owned = false;
};
} // namespace apex::mobile
