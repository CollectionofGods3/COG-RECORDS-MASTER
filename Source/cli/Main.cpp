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
#include <juce_audio_formats/juce_audio_formats.h>
#include <cstdio>
#include <random>
#include <map>
#include "../dsp/MasterChain.h"
#include "../dsp/LoudnessMeter.h"

namespace
{
struct Measurement { float integrated, shortMax, truePeak, lra, samplePeak; };

Measurement measure (const juce::AudioBuffer<float>& b, double fs)
{
    apex::LoudnessMeter m;
    m.prepare (fs, b.getNumChannels());
    m.process (b.getArrayOfReadPointers(), b.getNumChannels(), b.getNumSamples());
    float sp = 0;
    for (int c = 0; c < b.getNumChannels(); ++c) sp = std::max (sp, b.getMagnitude (c, 0, b.getNumSamples()));
    return { m.getIntegrated(), m.getShortTermMax(), m.getTruePeakDb(), m.getLRA(), (float) apex::gainToDb (sp) };
}

juce::AudioBuffer<float> render (const juce::AudioBuffer<float>& in, double fs, const apex::ChainParams& p)
{
    const int nCh = in.getNumChannels(), n = in.getNumSamples(), block = 1024;
    apex::MasterChain chain;
    chain.prepare (fs, block, nCh);
    chain.setParams (p);
    chain.reset();
    const int lat = chain.getLatency();
    juce::AudioBuffer<float> work (nCh, n + lat);
    work.clear();
    for (int c = 0; c < nCh; ++c) work.copyFrom (c, 0, in, c, 0, n);
    chain.process (work.getArrayOfWritePointers(), nCh, work.getNumSamples());
    juce::AudioBuffer<float> out (nCh, n);
    for (int c = 0; c < nCh; ++c) out.copyFrom (c, 0, work, c, lat, n);  // latency-compensated
    return out;
}

bool setParam (apex::ChainParams& p, const juce::String& name, float v)
{
    std::map<juce::String, float*> m = {
        { "inGain", &p.inGain }, { "hpfFreq", &p.hpfFreq }, { "lowGain", &p.lowGain }, { "lowFreq", &p.lowFreq },
        { "midGain", &p.midGain }, { "midFreq", &p.midFreq }, { "midQ", &p.midQ }, { "airGain", &p.airGain },
        { "airFreq", &p.airFreq }, { "compThresh", &p.compThresh }, { "compRatio", &p.compRatio },
        { "compAttack", &p.compAttack }, { "compRelease", &p.compRelease }, { "compMakeup", &p.compMakeup },
        { "compMix", &p.compMix }, { "satDrive", &p.satDrive }, { "satMix", &p.satMix }, { "width", &p.width },
        { "monoBelow", &p.monoBelow }, { "limDrive", &p.limDrive }, { "limCeiling", &p.limCeiling },
        { "limRelease", &p.limRelease } };
    auto it = m.find (name);
    if (it == m.end()) return false;
    *it->second = v;
    return true;
}

void printMeasure (const char* label, const Measurement& m)
{
    std::printf ("  %-8s integrated %6.2f LUFS | short-term max %6.2f | true peak %6.2f dBTP | sample peak %6.2f dBFS | LRA %4.1f LU | PLR %4.1f dB\n",
                 label, m.integrated, m.shortMax, m.truePeak, m.samplePeak, m.lra, m.truePeak - m.integrated);
}

int usage()
{
    std::puts ("usage: apex-master-cli <in> <out.wav|out.flac> [--target -14] [--ceiling -1] [--preset name|n]\n"
               "                      [--set param=value ...] [--bits 16|24|32] [--analyze] [--no-autogain] [--list-presets]");
    return 2;
}
} // namespace

int main (int argc, char** argv)
{
    juce::StringArray args;
    for (int i = 1; i < argc; ++i) args.add (argv[i]);

    if (args.contains ("--list-presets"))
    {
        int i = 0;
        for (auto& pr : apex::getPresets()) std::printf ("  %d  %s\n", i++, pr.name);
        return 0;
    }
    if (args.size() < 1) return usage();

    const bool analyzeOnly = args.contains ("--analyze");
    const bool noAutoGain = args.contains ("--no-autogain");
    float target = -14.0f, ceiling = -1.0f;
    int bits = 24;
    apex::ChainParams p = apex::getPresets()[0].p;
    std::vector<std::pair<juce::String, float>> overrides;
    juce::StringArray positional;

    for (int i = 0; i < args.size(); ++i)
    {
        const auto& a = args[i];
        auto next = [&] { return i + 1 < args.size() ? args[++i] : juce::String(); };
        if (a == "--target") target = next().getFloatValue();
        else if (a == "--ceiling") ceiling = next().getFloatValue();
        else if (a == "--bits") bits = next().getIntValue();
        else if (a == "--analyze" || a == "--no-autogain") {}
        else if (a == "--preset")
        {
            const auto v = next();
            bool found = false;
            int idx = 0;
            for (auto& pr : apex::getPresets())
            {
                if (v.equalsIgnoreCase (pr.name) || juce::String (pr.name).startsWithIgnoreCase (v)
                    || (v.containsOnly ("0123456789") && v.getIntValue() == idx))
                { p = pr.p; found = true; break; }
                ++idx;
            }
            if (! found) { std::fprintf (stderr, "unknown preset '%s'\n", v.toRawUTF8()); return 2; }
        }
        else if (a == "--set")
        {
            const auto kv = next();
            overrides.emplace_back (kv.upToFirstOccurrenceOf ("=", false, false),
                                    kv.fromFirstOccurrenceOf ("=", false, false).getFloatValue());
        }
        else if (a.startsWith ("--")) return usage();
        else positional.add (a);
    }
    if (positional.isEmpty() || (! analyzeOnly && positional.size() < 2)) return usage();
    if (bits != 16 && bits != 24 && bits != 32) return usage();
    for (auto& [k, v] : overrides)
        if (! setParam (p, k, v)) { std::fprintf (stderr, "unknown parameter '%s'\n", k.toRawUTF8()); return 2; }
    p.limCeiling = ceiling;

    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    const juce::File inFile = juce::File::getCurrentWorkingDirectory().getChildFile (positional[0]);
    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (inFile));
    if (! reader) { std::fprintf (stderr, "cannot read %s\n", inFile.getFullPathName().toRawUTF8()); return 1; }
    const double fs = reader->sampleRate;
    const int nCh = (int) std::min<unsigned> (reader->numChannels, 2);
    juce::AudioBuffer<float> in (nCh, (int) reader->lengthInSamples);
    reader->read (&in, 0, in.getNumSamples(), 0, true, nCh > 1);

    std::printf ("Apex Master | %s | %.0f Hz | %d ch | %.1f s\n", inFile.getFileName().toRawUTF8(), fs, nCh,
                 in.getNumSamples() / fs);
    const auto mIn = measure (in, fs);
    printMeasure ("INPUT", mIn);
    if (analyzeOnly) return 0;
    if (fs < 44100) std::puts ("  ! warning: DSPs require >= 44.1 kHz. Resample before distribution.");

    // Auto-gain: iterate limiter drive until integrated loudness lands on target.
    juce::AudioBuffer<float> out;
    Measurement mOut {};
    for (int iter = 0; iter < 8; ++iter)
    {
        out = render (in, fs, p);
        mOut = measure (out, fs);
        const float err = target - mOut.integrated;
        std::printf ("  pass %d: drive %+6.2f dB -> %6.2f LUFS (err %+5.2f)\n", iter + 1, p.limDrive, mOut.integrated, err);
        if (noAutoGain || std::abs (err) < 0.1f) break;
        // Above the limiter's knee each dB of drive yields < 1 dB of loudness: push a bit harder.
        p.limDrive = std::clamp (p.limDrive + err * (err > 0 ? 1.15f : 1.0f), -24.0f, 30.0f);
    }

    if (bits == 16)  // TPDF dither, +-1 LSB
    {
        std::mt19937 rng (1234567);
        std::uniform_real_distribution<float> u (-0.5f, 0.5f);
        const float lsb = 1.0f / 32768.0f;
        for (int c = 0; c < nCh; ++c)
            for (int i = 0; i < out.getNumSamples(); ++i)
                out.setSample (c, i, out.getSample (c, i) + (u (rng) + u (rng)) * lsb);
    }

    const juce::File outFile = juce::File::getCurrentWorkingDirectory().getChildFile (positional[1]);
    auto* fmt = fm.findFormatForFileExtension (outFile.getFileExtension());
    if (! fmt || ! (outFile.hasFileExtension ("wav") || outFile.hasFileExtension ("flac")))
    { std::fputs ("output must be .wav or .flac\n", stderr); return 1; }
    outFile.deleteFile();
    auto stream = std::make_unique<juce::FileOutputStream> (outFile);
    std::unique_ptr<juce::AudioFormatWriter> writer (
        fmt->createWriterFor (stream.get(), fs, (unsigned) nCh, bits == 32 && outFile.hasFileExtension ("flac") ? 24 : bits, {}, 0));
    if (! writer) { std::fputs ("cannot create writer\n", stderr); return 1; }
    stream.release();  // writer owns the stream now
    writer->writeFromAudioSampleBuffer (out, 0, out.getNumSamples());
    writer.reset();

    // Re-measure the file exactly as a DSP would receive it.
    std::unique_ptr<juce::AudioFormatReader> check (fm.createReaderFor (outFile));
    juce::AudioBuffer<float> final ((int) check->numChannels, (int) check->lengthInSamples);
    check->read (&final, 0, final.getNumSamples(), 0, true, true);
    const auto mF = measure (final, fs);
    printMeasure ("OUTPUT", mF);

    const bool tpOk = mF.truePeak <= ceiling + 0.05f, lufsOk = std::abs (mF.integrated - target) <= 0.5f;
    std::printf ("\nDistribution check (%s, %d-bit, %.0f Hz):\n", outFile.getFileName().toRawUTF8(), bits, fs);
    std::printf ("  [%s] true peak %.2f dBTP <= %.1f dBTP ceiling (prevents codec clipping on AAC/Ogg/Opus)\n",
                 tpOk ? "PASS" : "FAIL", mF.truePeak, ceiling);
    std::printf ("  [%s] integrated %.2f LUFS within 0.5 LU of %.1f target\n", lufsOk ? "PASS" : "WARN", mF.integrated, target);
    std::printf ("  [%s] sample rate >= 44.1 kHz, bit depth %d\n", fs >= 44100 && bits >= 16 ? "PASS" : "FAIL", bits);
    if (mF.truePeak - mF.integrated < 7.0f)
        std::puts ("  [NOTE] PLR < 7 dB: heavily limited. Streaming normalisation will turn this down, so loudness buys nothing.");
    return tpOk ? 0 : 3;
}
