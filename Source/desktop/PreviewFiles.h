#pragma once
#include <juce_core/juce_core.h>
#include <filesystem>

namespace apex::desktop
{
// Own only an application-created temporary directory; do not delete other files.
class PreviewFiles
{
public:
    ~PreviewFiles() { if (owned) directory.deleteRecursively(); }
    PreviewFiles() = default;
    PreviewFiles (const PreviewFiles&) = delete;
    PreviewFiles& operator= (const PreviewFiles&) = delete;

    juce::Result create()
    {
        if (owned) return juce::Result::ok();
        const auto root = juce::File::getSpecialLocation (juce::File::tempDirectory);
        for (int attempt = 0; attempt < 5; ++attempt)
        {
            const auto candidate = root.getChildFile ("ApexMaster-preview-" + juce::Uuid().toString());
            std::error_code ec;
            if (std::filesystem::create_directory (std::filesystem::u8path (candidate.getFullPathName().toStdString()), ec))
            {
                directory = candidate;
                owned = true;
                return juce::Result::ok();
            }
            if (ec && ec != std::errc::file_exists)
                return juce::Result::fail ("Could not create a temporary preview folder: " + juce::String (ec.message()));
        }
        return juce::Result::fail ("Could not create a unique temporary preview folder.");
    }

    juce::File newPreviewFile() const { return directory.getChildFile (juce::Uuid().toString() + ".wav"); }
private:
    juce::File directory;
    bool owned = false;
};

// The caller must explicitly approve before calling this function. Copy into a
// temporary sibling, then create the destination atomically without replacement.
inline juce::Result exportApprovedPreview (const juce::File& preview, const juce::File& destination)
{
    if (! preview.existsAsFile() || preview == destination || ! destination.hasFileExtension ("wav")
        || ! destination.getParentDirectory().isDirectory() || destination.exists() || destination.isSymbolicLink())
        return juce::Result::fail ("Choose a new WAV filename in an existing folder; existing files are never replaced.");
    juce::TemporaryFile temp (destination);
    {
        auto input = preview.createInputStream();
        juce::FileOutputStream output (temp.getFile());
        if (input == nullptr || input->failedToOpen() || output.failedToOpen())
            return juce::Result::fail ("Could not open the preview or destination for saving.");
        const auto expected = input->getTotalLength();
        const auto copied = output.writeFromInputStream (*input, -1);
        output.flush();
        if (copied != expected || input->getStatus().failed() || output.getStatus().failed())
            return juce::Result::fail ("Could not save the complete preview. No final WAV was created.");
    }
    std::error_code ec;
    std::filesystem::create_hard_link (std::filesystem::u8path (temp.getFile().getFullPathName().toStdString()),
                                       std::filesystem::u8path (destination.getFullPathName().toStdString()), ec);
    return ec ? juce::Result::fail ("Could not save without overwriting: " + juce::String (ec.message()))
              : juce::Result::ok();
}
} // namespace apex::desktop
