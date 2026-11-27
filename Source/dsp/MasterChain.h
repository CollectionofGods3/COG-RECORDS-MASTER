#pragma once
// Apex Master signal chain (shared by the plugin and the offline CLI):
//
//  in -> Input Trim -> Subsonic HPF -> Tone EQ (low shelf / mid bell / air shelf)
//     -> Glue Compressor (SC-HPF, soft knee, parallel mix)
//     -> Analog Color (4x oversampled asymmetric saturation) -> DC block
//     -> Stereo (M/S width + mono-bass below X Hz)
//     -> Limiter Drive -> True-Peak Limiter (look-ahead, ceiling in dBTP) -> out
#include <juce_dsp/juce_dsp.h>
#include <array>
#include "Biquad.h"
#include "TruePeakLimiter.h"

namespace apex
{
struct ChainParams
{
    float inGain = 0.0f;            // dB
    float hpfFreq = 20.0f;          // Hz
    float lowGain = 0.0f,  lowFreq = 100.0f;
    float midGain = 0.0f,  midFreq = 1500.0f, midQ = 0.8f;
    float airGain = 0.0f,  airFreq = 10000.0f;
    float compThresh = -12.0f, compRatio = 1.0f, compAttack = 20.0f, compRelease = 200.0f,
          compMakeup = 0.0f, compMix = 100.0f;
    float satDrive = 0.0f, satMix = 100.0f;      // %
    float width = 100.0f;                        // %
    float monoBelow = 0.0f;                      // Hz, 0 = off
    float limDrive = 0.0f, limCeiling = -1.0f, limRelease = 100.0f;

    bool operator== (const ChainParams&) const = default;
};

struct Preset { const char* name; ChainParams p; };

inline const std::array<Preset, 6>& getPresets()
{
    static const std::array<Preset, 6> presets = { {
        { "Transparent",       { 0, 20,  0, 100,   0,    1500, 0.8f,  0,    10000, -12, 1.0f, 20, 200, 0, 100, 0, 100, 100, 0, 0, -1, 100 } },
        { "Warm Analog",       { 0, 25,  1.5f, 90,  -0.8f, 2500, 0.7f,  0.5f, 12000, -14, 1.8f, 30, 250, 1, 100, 35, 80, 100, 120, 0, -1, 120 } },
        { "Bright & Open",     { 0, 25,  0.5f, 80,  -0.5f, 350,  0.8f,  2.5f, 11000, -12, 1.6f, 25, 200, 0.5f, 100, 10, 100, 115, 110, 0, -1, 90 } },
        { "Punch (Hip-Hop/Afrobeats)", { 0, 28, 2.0f, 70, -1.0f, 400, 0.9f, 1.5f, 10000, -16, 2.5f, 30, 120, 1.5f, 100, 20, 100, 105, 140, 0, -1, 60 } },
        { "Vocal Forward",     { 0, 30,  0.0f, 100, 1.5f,  3000, 0.6f,  1.5f, 12000, -14, 2.0f, 15, 180, 1, 100, 10, 100, 100, 120, 0, -1, 100 } },
        { "Loud & Dense",      { 0, 30,  1.0f, 80,  0.0f,  1500, 0.8f,  1.0f, 10000, -20, 3.0f, 10, 100, 3, 70, 40, 100, 105, 150, 0, -1, 40 } },
    } };
    return presets;
}

// Streaming targets (integrated LUFS). All stores accept -1 dBTP as a safe ceiling.
struct Target { const char* name; float lufs; float ceiling; };
inline const std::array<Target, 5>& getTargets()
{
    static const std::array<Target, 5> t = { {
        { "Spotify / YouTube / Tidal / Amazon (-14 LUFS)", -14.0f, -1.0f },
        { "Apple Music (-16 LUFS)",                       -16.0f, -1.0f },
        { "SoundCloud / Competitive (-11 LUFS)",          -11.0f, -1.0f },
        { "Club / DJ (-9 LUFS)",                           -9.0f, -1.0f },
        { "Broadcast EBU R128 (-23 LUFS)",                -23.0f, -1.0f },
    } };
    return t;
}

class MasterChain
{
public:
    void prepare (double sampleRate, int maxBlock, int numChannels)
    {
        fs = sampleRate;
        nCh = std::clamp (numChannels, 1, 2);
        os = std::make_unique<juce::dsp::Oversampling<float>> (
            (size_t) nCh, 2, juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, true, false);
        os->initProcessing ((size_t) maxBlock);
        // Integer pure-delay twin of the oversampler, used whenever Color is off (bit-transparent).
        osDelay = (int) std::lround (os->getLatencyInSamples());
        for (auto& d : dryDelay) d.assign ((size_t) osDelay + 1, 0.0f);
        osBuf.setSize (nCh, maxBlock);
        colorFadeStep = 1.0f / (float) (0.02 * sampleRate);   // 20 ms crossfade
        limiter.prepare (fs, nCh);
        maxBlockSize = maxBlock;
        inG.reset (fs, 0.05);  limG.reset (fs, 0.05);
        dcBlock.k = BiquadCoeffs::highPass (fs, 5.0);
        scHpf.k = BiquadCoeffs::highPass (fs, 90.0);
        dirty = true;
        reset();
    }

    void reset()
    {
        for (auto* b : { &hpf1, &hpf2, &low, &mid, &air, &dcBlock, &scHpf, &mono1, &mono2 }) b->reset();
        if (os) os->reset();
        for (auto& d : dryDelay) std::fill (d.begin(), d.end(), 0.0f);
        dPos = 0;
        colorMix = (p.satDrive > 0 && p.satMix > 0) ? 1.0f : 0.0f;
        limiter.reset();
        compEnv = 0;
        inG.setCurrentAndTargetValue ((float) dbToGain (p.inGain));
        limG.setCurrentAndTargetValue ((float) dbToGain (p.limDrive));
    }

    int getLatency() const { return osDelay + limiter.getLatency(); }

    void setParams (const ChainParams& np)
    {
        if (np == p && ! dirty) return;
        p = np;
        dirty = false;
        const double nyq = fs * 0.45;
        hpf1.k = hpf2.k = BiquadCoeffs::highPass (fs, p.hpfFreq);  // 24 dB/oct Linkwitz-Riley
        low.k = BiquadCoeffs::shelf (false, fs, p.lowFreq, 0.707, p.lowGain);
        mid.k = BiquadCoeffs::peak (fs, std::min<double> (p.midFreq, nyq), p.midQ, p.midGain);
        air.k = BiquadCoeffs::shelf (true, fs, std::min<double> (p.airFreq, nyq), 0.707, p.airGain);
        if (p.monoBelow > 0) mono1.k = mono2.k = BiquadCoeffs::highPass (fs, p.monoBelow);
        atk = std::exp (-1.0 / (std::max (p.compAttack, 0.05f) * 0.001 * fs));
        relC = std::exp (-1.0 / (std::max (p.compRelease, 1.0f) * 0.001 * fs));
        limiter.setCeilingDb (p.limCeiling);
        limiter.setRelease (p.limRelease);
        inG.setTargetValue ((float) dbToGain (p.inGain));
        limG.setTargetValue ((float) dbToGain (p.limDrive));
    }

    float getCompGrDb() const { return compGrDisplay; }
    float getLimiterGrDb() { float v = limiter.getGainReductionDb(); limiter.clearGrHold(); return v; }

    // Splits arbitrarily large host blocks into chunks the oversampler was prepared for.
    void process (float* const* ch, int numChannels, int n)
    {
        float* ptrs[2] {};
        for (int off = 0; off < n; off += maxBlockSize)
        {
            const int len = std::min (maxBlockSize, n - off);
            for (int k = 0; k < std::min (numChannels, 2); ++k) ptrs[k] = ch[k] + off;
            processChunk (ptrs, numChannels, len);
        }
    }

private:
    void processChunk (float* const* ch, int numChannels, int n)
    {
        const int c = std::min (numChannels, nCh);
        const bool eqLow = std::abs (p.lowGain) > 0.01f, eqMid = std::abs (p.midGain) > 0.01f,
                   eqAir = std::abs (p.airGain) > 0.01f;
        const double thr = p.compThresh, slope = 1.0 / std::max (1.0f, p.compRatio) - 1.0, knee = 6.0;
        const double makeup = dbToGain (p.compMakeup), mix = p.compMix * 0.01;
        double grMin = 0;

        // ---- Stage 1: trim, filters, EQ, glue compression (sample loop, linked stereo)
        for (int i = 0; i < n; ++i)
        {
            const double g = inG.getNextValue();
            double x[2] {}, sc = 0;
            for (int k = 0; k < c; ++k)
            {
                double v = ch[k][i] * g;
                v = hpf2.process (k, hpf1.process (k, v));
                if (eqLow) v = low.process (k, v);
                if (eqMid) v = mid.process (k, v);
                if (eqAir) v = air.process (k, v);
                x[k] = v;
                sc = std::max (sc, std::abs (scHpf.process (k, v)));
            }
            // Soft-knee gain computer in dB domain.
            const double lvl = gainToDb (sc), over = lvl - thr;
            double gr = 0;
            if (2 * over > knee) gr = slope * over;
            else if (2 * over > -knee) gr = slope * (over + knee / 2) * (over + knee / 2) / (2 * knee);
            compEnv = gr + (compEnv - gr) * (gr < compEnv ? atk : relC);
            grMin = std::min (grMin, compEnv);
            const double cg = dbToGain (compEnv) * makeup;
            for (int k = 0; k < c; ++k) ch[k][i] = (float) (x[k] * (1.0 - mix + mix * cg));
        }
        compGrDisplay = (float) grMin;

        // ---- Stage 2: analog color at 4x. The oversampled path always runs (warm filter state);
        // when Color is off we output an integer-delayed copy instead, crossfading on change.
        {
            for (int k = 0; k < c; ++k) osBuf.copyFrom (k, 0, ch[k], n);
            juce::dsp::AudioBlock<float> block (osBuf.getArrayOfWritePointers(), (size_t) c, (size_t) n);
            auto up = os->processSamplesUp (block);
            const float d = p.satDrive * 0.01f, wet = p.satMix * 0.01f;
            const bool colorOn = d > 0 && wet > 0;
            if (colorOn || colorMix > 0)
            {
                const float k = 1.0f + 5.0f * d, bias = 0.08f * d, tb = std::tanh (k * bias);
                for (size_t ci = 0; ci < up.getNumChannels(); ++ci)
                {
                    auto* s = up.getChannelPointer (ci);
                    for (size_t i = 0; i < up.getNumSamples(); ++i)
                    {
                        const float sat = (std::tanh (k * (s[i] + bias)) - tb) / k;  // ~unity gain at low level
                        s[i] += wet * (sat - s[i]);
                    }
                }
            }
            os->processSamplesDown (block);

            const float goal = colorOn ? 1.0f : 0.0f;
            for (int i = 0; i < n; ++i)
            {
                if (colorMix != goal)
                    colorMix = goal > colorMix ? std::min (goal, colorMix + colorFadeStep) : std::max (goal, colorMix - colorFadeStep);
                for (int k = 0; k < c; ++k)
                {
                    auto& dl = dryDelay[(size_t) k];
                    const float dry = osDelay > 0 ? dl[(size_t) dPos] : ch[k][i];
                    dl[(size_t) dPos] = ch[k][i];
                    ch[k][i] = colorMix <= 0 ? dry : dry + colorMix * (osBuf.getSample (k, i) - dry);
                }
                if (osDelay > 0) dPos = (dPos + 1) % osDelay;
            }
        }

        // ---- Stage 3: DC block, stereo image, limiter drive
        const double w = p.width * 0.01;
        const bool doMono = p.monoBelow > 0;
        for (int i = 0; i < n; ++i)
        {
            const double lg = limG.getNextValue();
            if (c == 2)
            {
                const double L = dcBlock.process (0, ch[0][i]), R = dcBlock.process (1, ch[1][i]);
                const double m = 0.5 * (L + R);
                double s = 0.5 * (L - R) * w;
                if (doMono) s = mono2.process (0, mono1.process (0, s));
                ch[0][i] = (float) ((m + s) * lg);
                ch[1][i] = (float) ((m - s) * lg);
            }
            else
                ch[0][i] = (float) (dcBlock.process (0, ch[0][i]) * lg);
        }

        // ---- Stage 4: true-peak brickwall
        limiter.process (ch, c, n);
    }

    double fs = 48000;
    int nCh = 2, maxBlockSize = 512;
    bool dirty = true;
    ChainParams p;
    Biquad hpf1, hpf2, low, mid, air, dcBlock, scHpf, mono1, mono2;
    double atk = 0.99, relC = 0.999, compEnv = 0;
    float compGrDisplay = 0;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> inG { 1.0f }, limG { 1.0f };
    std::unique_ptr<juce::dsp::Oversampling<float>> os;
    juce::AudioBuffer<float> osBuf;
    std::vector<float> dryDelay[2];
    int osDelay = 0, dPos = 0;
    float colorMix = 0, colorFadeStep = 0.001f;
    TruePeakLimiter limiter;
};
} // namespace apex
