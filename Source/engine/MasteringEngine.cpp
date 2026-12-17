// apex-master-cli: offline, DSP-ready mastering using the exact same chain as the plugin.
//
//   apex-master-cli <in.(wav|aif|flac|mp3)> <out.(wav|flac)> [options]
//     --target <lufs>      integrated loudness target (default -14)
//     --ceiling <dBTP>     true-peak ceiling (default -1.0)
//     --preset <name|n>    starting chain preset (see --list-presets)
//     --set name=value     override any chain parameter (repeatable)
//     --bits <16|24|32>    output bit depth (default 24; 16 gets TPDF dither)
//     --analyze            only measure the input, write nothing
//     --no-autogain        single pass with the given drive (no loudness targeting)
//     --no-overwrite       never replace an existing output file
#include <juce_audio_formats/juce_audio_formats.h>
#include <cstdio>
#include <random>
#include <map>
#include <cerrno>
#include <cstdlib>
#include <limits>
#include <filesystem>
#include <cstdarg>
#if defined(__linux__)
 #include <fcntl.h>
 #include <sys/syscall.h>
 #include <unistd.h>
#endif
#include <vector>
#include "../cli/Mp3Input.h"
#include "MasteringEngine.h"
#include "../dsp/MasterChain.h"
#include "AudioCore.h"

namespace
{
struct Logs
{
    juce::String output, errors;
    juce::var report;

    static void append (juce::String& destination, const char* format, va_list args)
    {
        va_list copy;
        va_copy (copy, args);
        const int size = std::vsnprintf (nullptr, 0, format, copy);
        va_end (copy);
        if (size < 0) return;
        std::vector<char> text (static_cast<std::size_t> (size) + 1);
        std::vsnprintf (text.data(), text.size(), format, args);
        destination += juce::String::fromUTF8 (text.data(), size);
    }
    void info (const char* format, ...) { va_list args; va_start (args, format); append (output, format, args); va_end (args); }
    void error (const char* format, ...) { va_list args; va_start (args, format); append (errors, format, args); va_end (args); }
    void line (const char* text) { output += juce::String::fromUTF8 (text) + "\n"; }
};

using apex::engine::Measurement;
using apex::engine::measure;
using apex::engine::render;

bool parseNumber (const juce::String& text, float& value)
{
    const auto utf8 = text.toStdString();
    char* end = nullptr;
    errno = 0;
    const float parsed = std::strtof (utf8.c_str(), &end);
    if (utf8.empty() || end == utf8.c_str() || *end != '\0' || errno == ERANGE || ! std::isfinite (parsed))
        return false;
    value = parsed;
    return true;
}

bool setParam (Logs& log, apex::ChainParams& p, const juce::String& name, float v)
{
    struct Entry { float* value; float min, max; };
    const std::map<juce::String, Entry> m = {
        { "inGain", { &p.inGain, -24, 24 } }, { "hpfFreq", { &p.hpfFreq, 10, 120 } },
        { "lowGain", { &p.lowGain, -12, 12 } }, { "lowFreq", { &p.lowFreq, 30, 400 } },
        { "midGain", { &p.midGain, -12, 12 } }, { "midFreq", { &p.midFreq, 200, 8000 } },
        { "midQ", { &p.midQ, 0.3f, 4 } }, { "airGain", { &p.airGain, -12, 12 } },
        { "airFreq", { &p.airFreq, 2000, 16000 } }, { "compThresh", { &p.compThresh, -40, 0 } },
        { "compRatio", { &p.compRatio, 1, 10 } }, { "compAttack", { &p.compAttack, 0.1f, 100 } },
        { "compRelease", { &p.compRelease, 10, 1000 } }, { "compMakeup", { &p.compMakeup, 0, 18 } },
        { "compMix", { &p.compMix, 0, 100 } }, { "satDrive", { &p.satDrive, 0, 100 } },
        { "satMix", { &p.satMix, 0, 100 } }, { "width", { &p.width, 0, 200 } },
        { "monoBelow", { &p.monoBelow, 0, 300 } }, { "limDrive", { &p.limDrive, -24, 30 } },
        { "limCeiling", { &p.limCeiling, -20, 0 } }, { "limRelease", { &p.limRelease, 1, 1000 } } };
    const auto it = m.find (name);
    if (it == m.end()) { log.error ("unknown parameter '%s'\n", name.toRawUTF8()); return false; }
    if (v < it->second.min || v > it->second.max)
    {
        log.error ("parameter %s must be between %.2f and %.2f\n",
                      name.toRawUTF8(), it->second.min, it->second.max);
        return false;
    }
    *it->second.value = v;
    return true;
}

void printMeasure (Logs& log, const char* label, const Measurement& m)
{
    log.info ("  %-8s integrated %6.2f LUFS | short-term max %6.2f | true peak %6.2f dBTP | sample peak %6.2f dBFS | LRA %4.1f LU | PLR %4.1f dB\n",
                 label, m.integrated, m.shortMax, m.truePeak, m.samplePeak, m.lra, m.truePeak - m.integrated);
}

int usage (Logs& log)
{
    log.line ("usage: apex-master-cli <in> <out.wav|out.flac> [--target -14] [--ceiling -1] [--preset name|n]\n"
               "                      [--set param=value ...] [--bits 16|24|32] [--analyze] [--no-autogain] [--no-overwrite] [--list-presets]");
    return 2;
}
} // namespace

static int execute (const juce::StringArray& args, Logs& log, const apex::engine::MasteringLimits& limits)
{
    using apex::engine::checkCancelled;
    using apex::engine::MasteringPhase;
    checkCancelled (limits.cancel);
    const auto phase = [&] (MasteringPhase next) {
        checkCancelled (limits.cancel);
        if (limits.onPhase) limits.onPhase (next);
        checkCancelled (limits.cancel);
    };

    if (args.contains ("--list-presets"))
    {
        int i = 0;
        for (auto& pr : apex::getPresets()) log.info ("  %d  %s\n", i++, pr.name);
        return 0;
    }
    if (args.size() < 1) return usage (log);

    const bool analyzeOnly = args.contains ("--analyze");
    const bool noAutoGain = args.contains ("--no-autogain");
    const bool noOverwrite = args.contains ("--no-overwrite");
    const bool machineReport = args.contains ("--machine-report");
    float target = -14.0f, ceiling = -1.0f;
    int bits = 24;
    apex::ChainParams p = apex::getPresets()[0].p;
    juce::String presetName = apex::getPresets()[0].name;
    std::vector<std::pair<juce::String, float>> overrides;
    juce::StringArray positional;

    bool ceilingExplicit = false;
    for (int i = 0; i < args.size(); ++i)
    {
        const auto& a = args[i];
        auto next = [&] { return i + 1 < args.size() ? args[++i] : juce::String(); };
        if (a == "--target" || a == "--ceiling" || a == "--bits")
        {
            const auto value = next();
            float v = 0;
            if (! parseNumber (value, v)) { log.error ("invalid value for %s\n", a.toRawUTF8()); return 2; }
            if (a == "--target") target = v;
            else if (a == "--ceiling") { ceiling = v; ceilingExplicit = true; }
            else if (v == 16 || v == 24 || v == 32) bits = (int) v;
            else { log.error ("%s", "bits must be 16, 24, or 32\n"); return 2; }
        }
        else if (a == "--analyze" || a == "--no-autogain" || a == "--no-overwrite" || a == "--machine-report") {}
        else if (a == "--preset")
        {
            const auto v = next();
            bool found = false;
            int idx = 0;
            for (auto& pr : apex::getPresets())
            {
                if (v.isNotEmpty() && (v.equalsIgnoreCase (pr.name) || juce::String (pr.name).startsWithIgnoreCase (v)
                    || (v.containsOnly ("0123456789") && v.getIntValue() == idx)))
                { p = pr.p; presetName = pr.name; found = true; break; }
                ++idx;
            }
            if (! found) { log.error ("unknown or missing preset '%s'\n", v.toRawUTF8()); return 2; }
        }
        else if (a == "--set")
        {
            const auto kv = next();
            float v = 0;
            if (! kv.containsChar ('=') || ! parseNumber (kv.fromFirstOccurrenceOf ("=", false, false), v))
            { log.error ("%s", "--set expects parameter=number\n"); return 2; }
            overrides.emplace_back (kv.upToFirstOccurrenceOf ("=", false, false), v);
        }
        else if (a.startsWith ("--")) return usage (log);
        else positional.add (a);
    }
    if (positional.size() != (analyzeOnly ? 1 : 2)) return usage (log);
    if (target < -70 || target > 0 || ceiling < -20 || ceiling > 0)
    { log.error ("%s", "target must be -70..0 LUFS and ceiling -20..0 dBTP\n"); return 2; }
    for (auto& [k, v] : overrides)
        if (! setParam (log, p, k, v)) return 2;
    if (ceilingExplicit) p.limCeiling = ceiling;
    else ceiling = p.limCeiling;

    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    const juce::File inFile = juce::File::getCurrentWorkingDirectory().getChildFile (positional[0]);
    juce::File outFile;
    juce::AudioFormat* fmt = nullptr;
    if (! analyzeOnly)
    {
        outFile = juce::File::getCurrentWorkingDirectory().getChildFile (positional[1]);
        if (outFile == inFile || outFile.isSymbolicLink())
        { log.error ("%s", "output must be a different, non-symlink file\n"); return 1; }
        if (noOverwrite && outFile.exists())
        { log.error ("%s", "output already exists; choose a new filename\n"); return 1; }
        if (outFile.exists())
        {
            // Catch hard links and paths through symlinked directories too.
            std::error_code ec;
            const bool same = std::filesystem::equivalent (
                std::filesystem::u8path (inFile.getFullPathName().toStdString()),
                std::filesystem::u8path (outFile.getFullPathName().toStdString()), ec);
            if (ec || same)
            { log.error ("%s", "output must not refer to the input file\n"); return 1; }
        }
        fmt = fm.findFormatForFileExtension (outFile.getFileExtension());
        if (! fmt || ! (outFile.hasFileExtension ("wav") || outFile.hasFileExtension ("flac")))
        { log.error ("%s", "output must be .wav or .flac\n"); return 1; }
        if (bits == 32 && outFile.hasFileExtension ("flac"))
        { log.error ("%s", "32-bit FLAC is not supported; choose 16 or 24 bits\n"); return 2; }
    }
    phase (MasteringPhase::decoding);
    juce::AudioBuffer<float> in;
    double fs = 0;
    if (inFile.hasFileExtension ("mp3"))
    {
        juce::String error;
        if (! readMp3 (inFile, in, fs, error, limits.maxInputFrames, limits.cancel))
        { log.error ("%s\n", error.toRawUTF8()); return 1; }
    }
    else
    {
        std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (inFile));
        if (! reader) { log.error ("cannot read %s\n", inFile.getFullPathName().toRawUTF8()); return 1; }
        fs = reader->sampleRate;
        if (! std::isfinite (fs) || fs < 8000 || fs > 384000 || reader->numChannels < 1 || reader->numChannels > 2
            || reader->lengthInSamples <= 0 || reader->lengthInSamples > std::numeric_limits<int>::max() - 100000)
        { log.error ("%s", "input must be non-empty mono/stereo audio at 8–384 kHz within the supported length\n"); return 1; }
        if (limits.maxInputFrames != 0 && static_cast<std::uint64_t> (reader->lengthInSamples) > limits.maxInputFrames)
        { log.error ("%s", "Input exceeds the configured audio length limit.\n"); return 1; }
        in.setSize ((int) reader->numChannels, (int) reader->lengthInSamples);
        for (int offset = 0; offset < in.getNumSamples();)
        {
            checkCancelled (limits.cancel);
            const int count = std::min (65536, in.getNumSamples() - offset);
            if (! reader->read (&in, offset, count, offset, true, in.getNumChannels() > 1))
            { log.error ("%s", "failed to read input audio\n"); return 1; }
            offset += count;
        }
    }
    const int nCh = in.getNumChannels();
    for (int c = 0; c < nCh; ++c)
        for (int i = 0; i < in.getNumSamples(); ++i)
        {
            if ((i & 8191) == 0) checkCancelled (limits.cancel);
            if (! std::isfinite (in.getSample (c, i)))
            { log.error ("%s", "input contains non-finite samples\n"); return 1; }
        }

    log.info ("Apex Master | %s | %.0f Hz | %d ch | %.1f s\n", inFile.getFileName().toRawUTF8(), fs, nCh,
                 in.getNumSamples() / fs);
    phase (MasteringPhase::analyzingInput);
    const auto mIn = measure (in, fs, limits.cancel);
    printMeasure (log, "INPUT", mIn);
    if (analyzeOnly) return 0;
    if (fs < 44100) { log.error ("%s", "mastering requires a sample rate of at least 44.1 kHz; resample first\n"); return 1; }
    if (mIn.integrated <= -70.0f && ! noAutoGain)
    { log.error ("%s", "cannot auto-target: input is too short or below the loudness gate\n"); return 4; }

    // Auto-gain: iterate limiter drive until integrated loudness lands on target.
    juce::AudioBuffer<float> out;
    Measurement mOut {};
    for (int iter = 0; iter < 8; ++iter)
    {
        // Drop the previous pass before allocating the next one.
        out.setSize (0, 0);
        phase (MasteringPhase::rendering);
        out = render (in, fs, p, limits.cancel);
        phase (MasteringPhase::analyzingOutput);
        mOut = measure (out, fs, limits.cancel);
        const float err = target - mOut.integrated;
        log.info ("  pass %d: drive %+6.2f dB -> %6.2f LUFS (err %+5.2f)\n", iter + 1, p.limDrive, mOut.integrated, err);
        if (noAutoGain || std::abs (err) < 0.1f || iter == 7) break;
        // Above the limiter's knee each dB of drive yields < 1 dB of loudness: push a bit harder.
        const float nextDrive = std::clamp (p.limDrive + err * (err > 0 ? 1.15f : 1.0f), -24.0f, 30.0f);
        if (nextDrive == p.limDrive) break;  // drive limit reached; the final check reports failure
        p.limDrive = nextDrive;
    }

    if (bits == 16)  // TPDF dither, +-1 LSB
    {
        std::mt19937 rng (1234567);
        std::uniform_real_distribution<float> u (-0.5f, 0.5f);
        const float lsb = 1.0f / 32768.0f;
        for (int c = 0; c < nCh; ++c)
            for (int i = 0; i < out.getNumSamples(); ++i)
            {
                if ((i & 8191) == 0) checkCancelled (limits.cancel);
                out.setSample (c, i, out.getSample (c, i) + (u (rng) + u (rng)) * lsb);
            }
    }

    // Write alongside the destination; never delete or replace it until the file
    // has been closed and verified. TemporaryFile cleans up failed writes.
    phase (MasteringPhase::writing);
    juce::TemporaryFile temp (outFile);
    auto stream = std::make_unique<juce::FileOutputStream> (temp.getFile());
    if (stream->failedToOpen()) { log.error ("%s", "cannot open temporary output\n"); return 1; }
    auto* rawStream = stream.get();
    std::unique_ptr<juce::AudioFormatWriter> writer (
        fmt->createWriterFor (stream.get(), fs, (unsigned) nCh, bits, {}, 0));
    if (! writer) { log.error ("%s", "cannot create writer for requested format\n"); return 1; }
    stream.release();
    bool wrote = true;
    for (int offset = 0; offset < out.getNumSamples();)
    {
        checkCancelled (limits.cancel);
        const int count = std::min (65536, out.getNumSamples() - offset);
        if (! writer->writeFromAudioSampleBuffer (out, offset, count)) { wrote = false; break; }
        offset += count;
    }
    const bool flushed = outFile.hasFileExtension ("flac") || writer->flush();
    rawStream->flush();
    const bool streamOk = rawStream->getStatus().wasOk();
    writer.reset();
    if (! wrote || ! flushed || ! streamOk) { log.error ("%s", "failed to write output audio\n"); return 1; }

    phase (MasteringPhase::verifying);
    const auto outputSamples = out.getNumSamples();
    // The encoded temporary is now complete; do not hold both the rendered and
    // re-read full-length outputs in memory during verification.
    out.setSize (0, 0);
    std::unique_ptr<juce::AudioFormatReader> check (fm.createReaderFor (temp.getFile()));
    if (! check || check->numChannels != (unsigned) nCh || check->lengthInSamples != outputSamples
        || check->sampleRate != fs || check->bitsPerSample != (unsigned) bits)
    { log.error ("%s", "written file could not be verified\n"); return 1; }
    juce::AudioBuffer<float> final (nCh, outputSamples);
    for (int offset = 0; offset < final.getNumSamples();)
    {
        checkCancelled (limits.cancel);
        const int count = std::min (65536, final.getNumSamples() - offset);
        if (! check->read (&final, offset, count, offset, true, nCh > 1))
        { log.error ("%s", "failed to re-read written audio\n"); return 1; }
        offset += count;
    }
    check.reset();
    const auto mF = measure (final, fs, limits.cancel);
    printMeasure (log, "OUTPUT", mF);
    phase (MasteringPhase::publishing);
    // Publishing is the commit point. Do not report cancellation after it.
    if (noOverwrite)
    {
        // Atomically create the destination only if it does not exist, even if
        // another process created it during rendering. Both files are on the same
        // filesystem because TemporaryFile is created beside the destination.
        std::error_code ec;
        std::filesystem::create_hard_link (
            std::filesystem::u8path (temp.getFile().getFullPathName().toStdString()),
            std::filesystem::u8path (outFile.getFullPathName().toStdString()), ec);
        if (ec)
        {
            // Hard links can be refused by the storage stack: a Huawei Android
            // device returned EACCES for link() inside app-private cache,
            // which broke every preview at the final publish step. Prefer an
            // atomic no-replace rename (Linux renameat2), then a
            // check-then-rename inside this serialized publish step. Desktop
            // and CLI keep link()'s cross-process guarantee wherever the
            // filesystem supports it (the common case, where this branch is
            // never taken).
            bool published = false;
           #if defined(__linux__) && defined (SYS_renameat2)
            const auto tempPath = temp.getFile().getFullPathName().toStdString();
            const auto outPath = outFile.getFullPathName().toStdString();
            published = ::syscall (SYS_renameat2, AT_FDCWD, tempPath.c_str(),
                                  AT_FDCWD, outPath.c_str(), 1u /* RENAME_NOREPLACE */) == 0;
           #endif
            if (! published && outFile.exists())
            { log.error ("cannot safely create output without replacing an existing file: %s\n", ec.message().c_str()); return 1; }
            if (! published && ! temp.overwriteTargetFileWithTemporary())
            { log.error ("%s", "cannot publish the verified output\n"); return 1; }
        }
    }
    else if (! temp.overwriteTargetFileWithTemporary())
    { log.error ("%s", "cannot replace destination with verified output\n"); return 1; }

    const bool tpOk = mF.truePeak <= ceiling + 0.05f;
    const bool lufsOk = mF.integrated > -70.0f && std::abs (mF.integrated - target) <= 0.5f;
    log.info ("\nDistribution check (%s, %d-bit, %.0f Hz):\n", outFile.getFileName().toRawUTF8(), bits, fs);
    log.info ("  [%s] true peak %.2f dBTP (ceiling %.1f dBTP, tolerance +0.05 dB; check lossy encodes separately)\n",
                 tpOk ? "PASS" : "FAIL", mF.truePeak, ceiling);
    log.info ("  [%s] integrated %.2f LUFS within 0.5 LU of %.1f target\n", noAutoGain ? "SKIP" : (lufsOk ? "PASS" : "FAIL"), mF.integrated, target);
    log.info ("  [%s] sample rate >= 44.1 kHz, bit depth %d\n", fs >= 44100 && bits >= 16 ? "PASS" : "FAIL", bits);
    if (mF.integrated > -70.0f && mF.truePeak - mF.integrated < 7.0f)
        log.line ("  [NOTE] PLR < 7 dB: heavily limited. Streaming normalisation will turn this down, so loudness buys nothing.");
    if (machineReport)
    {
        auto makeMeasurement = [] (const Measurement& m) {
            auto* obj = new juce::DynamicObject();
            obj->setProperty ("loudnessAvailable", m.integrated > -70.0f);
            obj->setProperty ("integrated", m.integrated);
            obj->setProperty ("truePeak", m.truePeak);
            obj->setProperty ("samplePeak", m.samplePeak);
            return juce::var (obj);
        };
        auto* settings = new juce::DynamicObject();
        settings->setProperty ("inGain", p.inGain);
        settings->setProperty ("hpfFreq", p.hpfFreq);
        settings->setProperty ("lowGain", p.lowGain);
        settings->setProperty ("lowFreq", p.lowFreq);
        settings->setProperty ("midGain", p.midGain);
        settings->setProperty ("midFreq", p.midFreq);
        settings->setProperty ("midQ", p.midQ);
        settings->setProperty ("airGain", p.airGain);
        settings->setProperty ("airFreq", p.airFreq);
        settings->setProperty ("compThresh", p.compThresh);
        settings->setProperty ("compRatio", p.compRatio);
        settings->setProperty ("compMix", p.compMix);
        settings->setProperty ("compAttack", p.compAttack);
        settings->setProperty ("compRelease", p.compRelease);
        settings->setProperty ("compMakeup", p.compMakeup);
        settings->setProperty ("satDrive", p.satDrive);
        settings->setProperty ("satMix", p.satMix);
        settings->setProperty ("width", p.width);
        settings->setProperty ("monoBelow", p.monoBelow);
        settings->setProperty ("limDrive", p.limDrive);
        settings->setProperty ("limRelease", p.limRelease);
        auto* obj = new juce::DynamicObject();
        obj->setProperty ("schema", 1);
        obj->setProperty ("preset", presetName);
        obj->setProperty ("target", target);
        obj->setProperty ("ceiling", ceiling);
        obj->setProperty ("sampleRate", fs);
        obj->setProperty ("channels", nCh);
        obj->setProperty ("bits", bits);
        obj->setProperty ("format", outFile.hasFileExtension ("wav") ? "WAV" : "FLAC");
        obj->setProperty ("input", makeMeasurement (mIn));
        obj->setProperty ("output", makeMeasurement (mF));
        obj->setProperty ("settings", juce::var (settings));
        obj->setProperty ("peakOk", tpOk);
        obj->setProperty ("loudnessOk", lufsOk);
        obj->setProperty ("loudnessChecked", ! noAutoGain);
        log.report = juce::var (obj);
        log.info ("APEX_MACHINE_REPORT:%s\n", juce::JSON::toString (log.report, true).toRawUTF8());
    }
    if (! tpOk) return 3;
    return noAutoGain || lufsOk ? 0 : 4;
}

namespace apex::engine
{
MasteringResult runMastering (const juce::StringArray& args, MasteringLimits limits)
{
    Logs log;
    try
    {
        const auto exitCode = execute (args, log, limits);
        return { exitCode, std::move (log.output), std::move (log.errors), std::move (log.report) };
    }
    catch (const Cancelled&)
    {
        return { 5, {}, "Processing cancelled.", {} };
    }
    catch (const std::bad_alloc&)
    {
        // Best effort only: some platforms may terminate the process on OOM.
        return { 1, {}, "Not enough memory to process this audio.", {} };
    }
}
} // namespace apex::engine
