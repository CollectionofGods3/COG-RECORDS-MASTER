#pragma once
#include <juce_core/juce_core.h>
#include <filesystem>

namespace apex::desktop
{
inline bool validReport (const juce::var& report)
{
    return report.isObject() && (int) report.getProperty ("schema", 0) == 1
        && report.getProperty ("input", {}).isObject() && report.getProperty ("output", {}).isObject()
        && report.getProperty ("settings", {}).isObject();
}

inline juce::String makeSummary (const juce::var& report)
{
    if (! validReport (report)) return "A structured report is unavailable. See the engine log below.";
    const auto before = report.getProperty ("input", {}), after = report.getProperty ("output", {});
    const auto s = report.getProperty ("settings", {});
    const auto num = [] (const juce::var& o, const char* key) { return (double) o.getProperty (key, 0.0); };
    const auto fmt = [] (double n, int dp = 1) { return juce::String (n, dp); };
    const double target = num (report, "target"), ceiling = num (report, "ceiling");
    const double inLufs = num (before, "integrated"), inPeak = num (before, "truePeak");
    const double outLufs = num (after, "integrated"), outPeak = num (after, "truePeak");
    const bool inLoud = (bool) before.getProperty ("loudnessAvailable", false);
    const bool outLoud = (bool) after.getProperty ("loudnessAvailable", false);
    juce::String text = "APEX MASTER - SONG SUMMARY\n\n";
    text << "Preset: " << report.getProperty ("preset", "Unknown").toString()
         << " | Reference: " << fmt (target) << " LUFS | Ceiling: " << fmt (ceiling) << " dBTP\n";
    text << "Format: " << fmt (num (report, "sampleRate"), 0) << " Hz, "
         << juce::String ((int) num (report, "channels")) << " channel(s), "
         << juce::String ((int) num (report, "bits")) << "-bit " << report.getProperty ("format", "audio").toString() << "\n\n";
    text << "BEFORE AND AFTER (estimated)\nInput: ";
    text << (inLoud ? fmt (inLufs, 2) + " LUFS" : juce::String ("loudness unavailable"));
    text << ", " << fmt (inPeak, 2) << " dBTP\nOutput: ";
    text << (outLoud ? fmt (outLufs, 2) + " LUFS" : juce::String ("loudness unavailable"));
    text << ", " << fmt (outPeak, 2) << " dBTP\n\n";
    text << "WHAT THE MEASUREMENTS SHOWED\n";
    if (inLoud && std::abs (target - inLufs) > 0.5)
        text << "- Input loudness was " << fmt (std::abs (target - inLufs), 1)
             << " LU " << (inLufs < target ? "below" : "above") << " the chosen reference. "
             << "That difference is not necessarily a problem.\n";
    else if (inLoud)
        text << "- Input loudness was within 0.5 LU of the chosen reference.\n";
    else
        text << "- Input integrated loudness could not be measured reliably.\n";
    if (inPeak > ceiling)
        text << "- Input true peak was above the selected output ceiling; this does not by itself prove clipping.\n";
    else
        text << "- Input true peak was at or below the selected output ceiling.\n";
    if (inLoud && inPeak - inLufs < 7.0)
        text << "- The input peak-to-loudness ratio was below 7 dB, which may indicate limited dynamics.\n";
    text << "\nPROCESSING USED\n";
    text << "- Input trim " << fmt (num (s, "inGain")) << " dB.\n";
    text << "- Internal subsonic high-pass at " << fmt (num (s, "hpfFreq"), 0) << " Hz and DC removal.\n";
    text << "- Tone EQ: low " << fmt (num (s, "lowGain")) << " dB at " << fmt (num (s, "lowFreq"), 0)
         << " Hz; mid " << fmt (num (s, "midGain")) << " dB at " << fmt (num (s, "midFreq"), 0)
         << " Hz (Q " << fmt (num (s, "midQ"), 2) << "); air " << fmt (num (s, "airGain"))
         << " dB at " << fmt (num (s, "airFreq"), 0) << " Hz (zero means neutral).\n";
    text << "- Glue compression: threshold " << fmt (num (s, "compThresh")) << " dB, "
         << fmt (num (s, "compRatio")) << ":1 ratio, attack " << fmt (num (s, "compAttack"))
         << " ms, release " << fmt (num (s, "compRelease")) << " ms, makeup " << fmt (num (s, "compMakeup"))
         << " dB, mix " << fmt (num (s, "compMix"), 0) << "%.\n";
    if (num (s, "satDrive") > 0 && num (s, "satMix") > 0)
        text << "- Analog color: " << fmt (num (s, "satDrive"), 0) << "% drive, " << fmt (num (s, "satMix"), 0) << "% mix.\n";
    else text << "- Analog color was off.\n";
    text << "- Stereo width " << fmt (num (s, "width"), 0) << "%";
    if (num (s, "monoBelow") > 0) text << ", mono bass below " << fmt (num (s, "monoBelow"), 0) << " Hz";
    text << ".\n- True-peak-aware limiter: final drive " << fmt (num (s, "limDrive"), 2)
         << " dB; selected ceiling " << fmt (ceiling) << " dBTP; release " << fmt (num (s, "limRelease")) << " ms.\n";
    text << "These are built-in stages, not third-party plugins.\n\n";
    text << "OUTPUT CHECKS\nTrue peak: " << ((bool) report.getProperty ("peakOk", false) ? "PASS" : "FAIL")
         << " (0.05 dB tolerance).\nLoudness: ";
    if (! (bool) report.getProperty ("loudnessChecked", false)) text << "NOT CHECKED";
    else text << ((bool) report.getProperty ("loudnessOk", false) ? "PASS" : "FAIL");
    text << " (within 0.5 LU of reference).\n\n";
    text << "IMPORTANT: This is a measurement-based mastering summary, not a diagnosis of the mix. "
            "The app does not separate or remix instruments, identify every musical issue, or know the artist's intent. "
            "Listen to the result, measure it independently, and check lossy encodes before release.\n";
    return text;
}

// Create a sibling report without ever replacing another file. A failure here
// does not affect the already saved master.
inline juce::Result saveSummary (const juce::File& audioFile, const juce::String& summary, juce::File& destination)
{
    destination = audioFile.getSiblingFile (audioFile.getFileNameWithoutExtension() + ".mastering-report.txt");
    juce::TemporaryFile temp (destination);
    {
        juce::FileOutputStream stream (temp.getFile());
        if (stream.failedToOpen() || ! stream.writeText (summary, false, false, "\n"))
            return juce::Result::fail ("Could not write the summary file.");
        stream.flush();
        if (stream.getStatus().failed()) return juce::Result::fail ("Could not flush the summary file.");
    }
    std::error_code ec;
    std::filesystem::create_hard_link (std::filesystem::u8path (temp.getFile().getFullPathName().toStdString()),
                                       std::filesystem::u8path (destination.getFullPathName().toStdString()), ec);
    return ec ? juce::Result::fail ("Could not save summary without overwriting: " + juce::String (ec.message()))
              : juce::Result::ok();
}
} // namespace apex::desktop
