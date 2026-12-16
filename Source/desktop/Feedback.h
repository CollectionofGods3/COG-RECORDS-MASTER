#pragma once
#include <juce_core/juce_core.h>
#include <array>

namespace apex::desktop
{
struct FeedbackEntry { int preset = 0, target = 0, rating = 0, reason = 0; juce::String description; bool eligibleForRecommendation = true; };
struct FeedbackData { bool automatic = true; juce::Array<FeedbackEntry> entries; };

class FeedbackStore
{
public:
    explicit FeedbackStore (juce::File fileIn) : file (std::move (fileIn)) {}
    static juce::File defaultFile()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
            .getChildFile ("ApexMaster").getChildFile ("feedback.json");
    }

    juce::Result load (FeedbackData& data) const
    {
        juce::InterProcessLock lock (lockName());
        if (! lock.enter (1000)) return juce::Result::fail ("Feedback is in use by another instance.");
        auto result = readUnlocked (data);
        lock.exit();
        return result;
    }

    juce::Result record (FeedbackEntry entry)
    {
        if (! valid (entry)) return juce::Result::fail ("Please add a rating or a description (up to 1000 characters).");
        return update ([&] (FeedbackData& d) {
            if (d.entries.size() >= 1000) d.entries.remove (0);
            d.entries.add (entry);
        });
    }
    juce::Result setAutomatic (bool enabled) { return update ([&] (FeedbackData& d) { d.automatic = enabled; }); }
    juce::Result clear (bool automatic)
    {
        // Clearing is also the recovery path for a malformed feedback file.
        juce::InterProcessLock lock (lockName());
        if (! lock.enter (1000)) return juce::Result::fail ("Feedback is in use by another instance.");
        juce::Result result = juce::Result::ok();
        if (file.exists() && ! file.deleteFile()) result = juce::Result::fail ("Could not remove local feedback.");
        if (result.wasOk()) { FeedbackData data; data.automatic = automatic; result = writeUnlocked (data); }
        lock.exit();
        return result;
    }

    // Ratings describe the user's preference for a preset/target pair, not audio quality.
    // Apply only a positively rated pair with at least two ratings, using a neutral prior
    // to temper small samples. Users can always change the selected values afterwards.
    static bool recommend (const FeedbackData& data, int& preset, int& target)
    {
        std::array<int, 30> counts {}, sums {};
        for (const auto& e : data.entries)
            if (valid (e) && e.rating > 0 && e.eligibleForRecommendation) { const auto i = (size_t) ((e.preset - 1) * 5 + e.target - 1); ++counts[i]; sums[i] += e.rating; }
        double best = 0.0;
        int chosen = -1;
        for (int i = 0; i < 30; ++i)
        {
            if (counts[(size_t) i] < 2) continue;
            const double score = (sums[(size_t) i] - 3.0 * counts[(size_t) i]) / (counts[(size_t) i] + 3.0);
            if (score > best) { best = score; chosen = i; }
        }
        if (chosen < 0) return false;
        preset = chosen / 5 + 1; target = chosen % 5 + 1;
        return true;
    }

private:
    static bool valid (const FeedbackEntry& e)
    { return e.preset >= 1 && e.preset <= 6 && e.target >= 1 && e.target <= 5 && e.rating >= 0 && e.rating <= 5 && e.reason >= 1 && e.reason <= 7
             && e.description.length() <= 1000 && (e.rating > 0 || e.description.trim().isNotEmpty()); }
    juce::String lockName() const { return "ApexMasterFeedback_" + juce::String::toHexString (file.getFullPathName().hashCode64()); }

    juce::Result readUnlocked (FeedbackData& data) const
    {
        data = {};
        if (! file.exists()) return juce::Result::ok();
        if (! file.existsAsFile() || file.getSize() > 1024 * 1024)
            return juce::Result::fail ("Feedback file is invalid or too large; it was not changed.");
        juce::var root;
        if (juce::JSON::parse (file.loadFileAsString(), root).failed() || ! root.isObject()
            || ((int) root.getProperty ("version", 0) != 1 && (int) root.getProperty ("version", 0) != 2) || ! root.getProperty ("entries", {}).isArray())
            return juce::Result::fail ("Feedback file is unreadable; it was not changed.");
        data.automatic = (bool) root.getProperty ("automatic", true);
        auto* entries = root.getProperty ("entries", {}).getArray();
        if (entries == nullptr || entries->size() > 1000) return juce::Result::fail ("Feedback file is invalid; it was not changed.");
        for (const auto& item : *entries)
        {
            FeedbackEntry e { (int) item.getProperty ("preset", 0), (int) item.getProperty ("target", 0),
                              (int) item.getProperty ("rating", 0), (int) item.getProperty ("reason", 0),
                              item.getProperty ("description", "").toString(),
                              (bool) item.getProperty ("eligibleForRecommendation", true) };
            if (! valid (e)) return juce::Result::fail ("Feedback file contains invalid entries; it was not changed.");
            data.entries.add (e);
        }
        return juce::Result::ok();
    }

    template <typename Fn> juce::Result update (Fn fn)
    {
        juce::InterProcessLock lock (lockName());
        if (! lock.enter (1000)) return juce::Result::fail ("Feedback is in use by another instance.");
        FeedbackData data;
        auto result = readUnlocked (data);
        if (result.wasOk())
        {
            fn (data);
            result = writeUnlocked (data);
        }
        lock.exit();
        return result;
    }

    juce::Result writeUnlocked (const FeedbackData& data) const
    {
        if (file.getParentDirectory().createDirectory().failed()) return juce::Result::fail ("Could not create the local feedback folder.");
        juce::Array<juce::var> items;
        for (const auto& e : data.entries)
        {
            auto* item = new juce::DynamicObject();
            item->setProperty ("preset", e.preset); item->setProperty ("target", e.target);
            item->setProperty ("rating", e.rating); item->setProperty ("reason", e.reason);
            item->setProperty ("description", e.description);
            item->setProperty ("eligibleForRecommendation", e.eligibleForRecommendation);
            items.add (juce::var (item));
        }
        auto* root = new juce::DynamicObject();
        root->setProperty ("version", 2); root->setProperty ("automatic", data.automatic);
        root->setProperty ("entries", juce::var (items));
        juce::TemporaryFile temp (file);
        {
            juce::FileOutputStream stream (temp.getFile());
            const auto text = juce::JSON::toString (juce::var (root), true);
            if (text.getNumBytesAsUTF8() > 1024 * 1024)
                return juce::Result::fail ("Feedback storage is full; clear old feedback before adding more.");
            if (stream.failedToOpen() || ! stream.writeText (text, false, false, "\n"))
                return juce::Result::fail ("Could not save local feedback.");
            stream.flush();
            if (stream.getStatus().failed()) return juce::Result::fail ("Could not flush local feedback.");
        }
        return temp.overwriteTargetFileWithTemporary() ? juce::Result::ok() : juce::Result::fail ("Could not replace local feedback file.");
    }

    juce::File file;
};
} // namespace apex::desktop
