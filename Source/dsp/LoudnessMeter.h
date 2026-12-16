#pragma once
// ITU-R BS.1770-4 / EBU R128 loudness meter: momentary (400 ms), short-term (3 s),
// gated integrated loudness, loudness range (EBU Tech 3342) and max true peak.
// process() runs on the audio thread; getters are lock-free (atomics).
#include <atomic>
#include <array>
#include <cmath>
#include <algorithm>
#include "Biquad.h"
#include "TruePeak.h"

namespace apex
{
class LoudnessMeter
{
public:
    void prepare (double sampleRate, int numChannels)
    {
        fs = sampleRate;
        nCh = std::min (numChannels, 2);
        // K-weighting (pre-filter + RLB), parameters from BS.1770 re-derived for any fs.
        pre.k = BiquadCoeffs::shelf (true, fs, 1681.974450955533, 0.7071752369554196, 3.999843853973347);
        rlb.k = BiquadCoeffs::highPass (fs, 38.13547087602444, 0.5003270373238773);
        subBlockLen = (int) std::lround (fs * 0.1);  // 100 ms hop
        resetAll();
    }

    void requestReset() { resetFlag.store (true); }

    void process (const float* const* ch, int numChannels, int n)
    {
        if (resetFlag.exchange (false)) resetAll();
        const int c = std::min (numChannels, nCh);
        for (int i = 0; i < n; ++i)
        {
            for (int k = 0; k < c; ++k)
            {
                const double x = ch[k][i];
                const double y = rlb.process (k, pre.process (k, x));
                acc[k] += y * y;
                tpMax = std::max (tpMax, std::max (std::abs (x), tp.pushAndPeak (k, x)));
            }
            if (++subCount == subBlockLen) finishSubBlock();
        }
        truePeakDb.store ((float) gainToDb (tpMax));
    }

    // End-of-stream only: flush the interpolator without extending loudness windows.
    // Subsequent process() calls start with a zero-padded interpolation history.
    void finishTruePeak()
    {
        for (int i = 0; i < TruePeakInterpolator::kTaps; ++i)
            for (int k = 0; k < nCh; ++k)
                tpMax = std::max (tpMax, tp.pushAndPeak (k, 0.0));
        truePeakDb.store ((float) gainToDb (tpMax));
    }

    float getMomentary()  const { return momentary.load(); }
    float getShortTerm()  const { return shortTerm.load(); }
    float getShortTermMax() const { return shortTermMax.load(); }
    float getIntegrated() const { return integrated.load(); }
    float getTruePeakDb() const { return truePeakDb.load(); }
    float getLRA()        const { return lra.load(); }

private:
    static constexpr double kFloor = -70.0;           // absolute gate (LUFS)
    static constexpr int kBins = 1000;                // 0.1 LU bins from -70 to +30
    static double toLufs (double power) { return power > 0 ? -0.691 + 10.0 * std::log10 (power) : -200.0; }
    static int binOf (double lufs) { return std::clamp ((int) ((lufs - kFloor) * 10.0), 0, kBins - 1); }

    void resetAll()
    {
        pre.reset(); rlb.reset(); tp.reset();
        acc = { 0, 0 }; subCount = 0; ringPos = 0; ringFill = 0;
        ring.fill (0.0);
        intCount.fill (0); intPower.fill (0.0); stHist.fill (0);
        tpMax = 0;
        momentary = shortTerm = shortTermMax = integrated = -70.0f; lra = 0.0f; truePeakDb = -150.0f;
    }

    void finishSubBlock()
    {
        // Mean square per sub-block, summed across channels (L/R weights = 1.0).
        double p = 0;
        for (int k = 0; k < nCh; ++k) { p += acc[k] / subBlockLen; acc[k] = 0; }
        subCount = 0;
        ring[ringPos] = p;
        ringPos = (ringPos + 1) % kRing;
        ringFill = std::min (ringFill + 1, kRing);

        auto meanOf = [&] (int count) {
            double s = 0;
            for (int j = 1; j <= count; ++j) s += ring[(ringPos - j + kRing) % kRing];
            return s / count;
        };

        if (ringFill >= 4)
        {
            const double mPow = meanOf (4);
            const double mL = toLufs (mPow);
            momentary.store ((float) std::max (mL, -70.0));
            if (mL > kFloor) { const int b = binOf (mL); intCount[b]++; intPower[b] += mPow; }
            updateIntegrated();
        }
        if (ringFill >= 30)
        {
            const double sL = toLufs (meanOf (30));
            shortTerm.store ((float) std::max (sL, -70.0));
            shortTermMax.store (std::max (shortTermMax.load(), (float) sL));
            if (sL > kFloor) { stHist[binOf (sL)]++; updateLRA(); }
        }
    }

    void updateIntegrated()
    {
        long n = 0; double s = 0;
        for (int b = 0; b < kBins; ++b) { n += intCount[b]; s += intPower[b]; }
        if (n == 0) return;
        const double gate = toLufs (s / n) - 10.0;   // relative gate
        long n2 = 0; double s2 = 0;
        for (int b = binOf (gate); b < kBins; ++b) { n2 += intCount[b]; s2 += intPower[b]; }
        if (n2 > 0) integrated.store ((float) toLufs (s2 / n2));
    }

    void updateLRA()
    {
        // EBU 3342: short-term values, abs gate -70, relative gate -20 LU, 10th..95th percentile.
        long n = 0; double s = 0;
        for (int b = 0; b < kBins; ++b)
            if (stHist[b]) { n += stHist[b]; s += stHist[b] * std::pow (10.0, (kFloor + (b + 0.5) * 0.1 + 0.691) / 10.0); }
        if (n == 0) return;
        const int g = binOf (toLufs (s / n) - 20.0);
        long total = 0;
        for (int b = g; b < kBins; ++b) total += stHist[b];
        if (total < 2) return;
        auto pct = [&] (double q) {
            long target = (long) std::ceil (q * total), run = 0;
            for (int b = g; b < kBins; ++b) { run += stHist[b]; if (run >= target) return kFloor + (b + 0.5) * 0.1; }
            return kFloor;
        };
        lra.store ((float) (pct (0.95) - pct (0.10)));
    }

    static constexpr int kRing = 30;
    double fs = 48000;
    int nCh = 2, subBlockLen = 4800, subCount = 0, ringPos = 0, ringFill = 0;
    Biquad pre, rlb;
    TruePeakInterpolator tp;
    std::array<double, 2> acc {};
    std::array<double, kRing> ring {};
    std::array<long, kBins> intCount {}, stHist {};
    std::array<double, kBins> intPower {};
    double tpMax = 0;
    std::atomic<bool> resetFlag { false };
    std::atomic<float> momentary { -70 }, shortTerm { -70 }, shortTermMax { -70 }, integrated { -70 },
                       truePeakDb { -150 }, lra { 0 };
};
} // namespace apex
