#pragma once
// 8x polyphase windowed-sinc interpolator for inter-sample (true) peak detection,
// in the spirit of ITU-R BS.1770-4 Annex 2 (spec minimum is 4x; 8x x 32 taps reads conservatively up to 20 kHz).
#include <array>
#include <cmath>
#include <algorithm>
#include "Biquad.h"

namespace apex
{
class TruePeakInterpolator
{
public:
    static constexpr int kPhases = 8;
    static constexpr int kTaps = 32;              // per phase -> 256-tap prototype
    static constexpr int kDelay = kTaps / 2;      // ~ group delay in input samples

    TruePeakInterpolator()
    {
        constexpr int N = kPhases * kTaps;
        const double centre = N / 2.0, beta = 7.0;   // phase 0 == exact input delayed kDelay
        auto bessel0 = [] (double x) {
            double sum = 1, term = 1;
            for (int k = 1; k < 30; ++k) { term *= (x / (2 * k)) * (x / (2 * k)); sum += term; }
            return sum;
        };
        for (int p = 0; p < kPhases; ++p)
        {
            double norm = 0;
            for (int j = 0; j < kTaps; ++j)
            {
                const int n = p + kPhases * j;
                const double t = (n - centre) / kPhases;
                const double sinc = std::abs (t) < 1e-12 ? 1.0 : std::sin (kPi * t) / (kPi * t);
                const double r = (n - centre) / (centre + 1);
                const double win = bessel0 (beta * std::sqrt (std::max (0.0, 1 - r * r))) / bessel0 (beta);
                coeffs[p][j] = sinc * win;
                norm += coeffs[p][j];
            }
            for (auto& c : coeffs[p]) c /= norm;  // unity DC gain per phase
        }
        reset();
    }

    void reset() { for (auto& h : hist) h.fill (0.0); pos = { 0, 0 }; }

    // Push one sample for channel ch; returns max |interpolated| over the 4 phases.
    inline double pushAndPeak (int ch, double x)
    {
        auto& h = hist[ch];
        // Doubled ring buffer: write twice so a contiguous window is always available.
        h[pos[ch]] = h[pos[ch] + kTaps] = x;
        const double* w = &h[pos[ch] + 1];  // oldest -> newest over kTaps samples
        pos[ch] = (pos[ch] + 1) % kTaps;
        double peak = 0;
        for (int p = 0; p < kPhases; ++p)
        {
            double acc = 0;
            for (int j = 0; j < kTaps; ++j) acc += coeffs[p][j] * w[kTaps - 1 - j];
            peak = std::max (peak, std::abs (acc));
        }
        return peak;
    }

private:
    std::array<std::array<double, kTaps>, kPhases> coeffs {};
    std::array<std::array<double, 2 * kTaps>, 2> hist {};
    std::array<int, 2> pos {};
};
} // namespace apex
