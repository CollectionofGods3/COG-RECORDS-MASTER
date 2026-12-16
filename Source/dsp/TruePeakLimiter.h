#pragma once
// Look-ahead, stereo-linked, true-peak-aware brickwall limiter.
//
// Gain computation (per sample, linked across channels):
//   g_req(n) = min(1, ceiling / truePeak(n))          true peak from 8x interpolation
//   h(n)     = min over g_req[n .. n+L]                 (sliding-window minimum, O(1) amortised)
//   g(n)     = mean of h[n-L+1 .. n]                    (box filter -> smooth linear attack ramp)
// The min-hold and box smooth the attack; release remains below the box output.
// Changing gain and sample clipping can introduce new inter-sample peaks, so the
// output must still be measured independently against the desired ceiling.
#include <vector>
#include <utility>
#include <cmath>
#include <algorithm>
#include "TruePeak.h"

namespace apex
{
class TruePeakLimiter
{
public:
    void prepare (double sampleRate, int numChannels, double lookaheadMs = 1.5)
    {
        fs = sampleRate;
        nCh = std::min (numChannels, 2);
        L = std::max (1, (int) std::lround (fs * lookaheadMs / 1000.0));
        delayLen = L + TruePeakInterpolator::kDelay;
        for (auto& d : delay) d.assign ((size_t) delayLen + 1, 0.0f);
        box.assign ((size_t) L, 1.0);
        minQ.resize ((size_t) L + 2);
        reset();
        setRelease (releaseMs);
    }

    void reset()
    {
        for (auto& d : delay) std::fill (d.begin(), d.end(), 0.0f);
        std::fill (box.begin(), box.end(), 1.0);
        boxSum = L; boxPos = 0; dPos = 0; n = 0; env = 1.0; qHead = qSize = 0; minGainSinceRead = 1.0; tp.reset();
    }

    int getLatency() const { return delayLen; }
    void setCeilingDb (double db) { ceiling = dbToGain (db - 0.05); hardCeil = (float) dbToGain (db); } // 0.05 dB safety
    void setRelease (double ms) { releaseMs = ms; rel = std::exp (-1.0 / (std::max (ms, 0.1) * 0.001 * fs)); }
    float getGainReductionDb() const { return (float) gainToDb (minGainSinceRead); }
    void clearGrHold() { minGainSinceRead = 1.0; }

    void process (float* const* ch, int numChannels, int numSamples)
    {
        const int c = std::min (numChannels, nCh);
        for (int i = 0; i < numSamples; ++i)
        {
            // 1) Detect true peak of the incoming sample (also the plain sample peak).
            double peak = 0;
            for (int k = 0; k < c; ++k)
            {
                const double x = ch[k][i];
                peak = std::max (peak, tp.pushAndPeak (k, x));  // includes exact sample (phase 0)
            }
            const double gReq = peak > ceiling ? ceiling / peak : 1.0;

            // 2) Sliding minimum over the last L+1 requirements (monotonic deque).
            // Expire first, leaving room for the new entry in the preallocated ring.
            while (qSize > 0 && minQ[qHead].first <= n - (L + 1))
            { qHead = (qHead + 1) % minQ.size(); --qSize; }
            while (qSize > 0 && minQ[(qHead + qSize - 1) % minQ.size()].second >= gReq)
                --qSize;
            minQ[(qHead + qSize) % minQ.size()] = { n, gReq };
            ++qSize;
            const double h = minQ[qHead].second;

            // 3) Box filter -> linear attack ramp.
            boxSum += h - box[(size_t) boxPos];
            box[(size_t) boxPos] = h;
            boxPos = (boxPos + 1) % L;
            const double target = std::min (1.0, boxSum / L);

            // 4) Release (only ever below target).
            env = target < env ? target : target + (env - target) * rel;
            minGainSinceRead = std::min (minGainSinceRead, env);

            // 5) Apply to delayed audio, with a sample-level safety clip that should never engage.
            for (int k = 0; k < c; ++k)
            {
                auto& d = delay[(size_t) k];
                const float delayed = d[(size_t) dPos];
                d[(size_t) dPos] = ch[k][i];
                ch[k][i] = std::clamp ((float) (delayed * env), -hardCeil, hardCeil);
            }
            dPos = (dPos + 1) % (delayLen);
            ++n;
            if ((n & 0xFFFF) == 0) { boxSum = 0; for (double v : box) boxSum += v; } // kill drift
        }
    }

private:
    double fs = 48000, ceiling = 0.89, rel = 0.999, releaseMs = 100, env = 1, boxSum = 0;
    double minGainSinceRead = 1;
    float hardCeil = 0.891f;
    int nCh = 2, L = 72, delayLen = 80, boxPos = 0, dPos = 0;
    long long n = 0;
    std::vector<float> delay[2];
    std::vector<double> box;
    std::vector<std::pair<long long, double>> minQ;
    size_t qHead = 0, qSize = 0;
    TruePeakInterpolator tp;
};
} // namespace apex
