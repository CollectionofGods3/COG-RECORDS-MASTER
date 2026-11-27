#pragma once
// Framework-free RBJ biquads (transposed direct form II, double-precision state).
#include <cmath>

namespace apex
{
constexpr double kPi = 3.14159265358979323846;

inline double dbToGain (double db) { return std::pow (10.0, db / 20.0); }
inline double gainToDb (double g, double floorDb = -150.0)
{
    return g > 0.0 ? std::fmax (20.0 * std::log10 (g), floorDb) : floorDb;
}

struct BiquadCoeffs
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;

    static BiquadCoeffs normalise (double b0, double b1, double b2, double a0, double a1, double a2)
    {
        return { b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0 };
    }

    static BiquadCoeffs highPass (double fs, double f, double q = 0.70710678)
    {
        const double w = 2 * kPi * f / fs, c = std::cos (w), al = std::sin (w) / (2 * q);
        return normalise ((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + al, -2 * c, 1 - al);
    }

    static BiquadCoeffs peak (double fs, double f, double q, double gainDb)
    {
        const double A = std::pow (10.0, gainDb / 40.0), w = 2 * kPi * f / fs;
        const double c = std::cos (w), al = std::sin (w) / (2 * q);
        return normalise (1 + al * A, -2 * c, 1 - al * A, 1 + al / A, -2 * c, 1 - al / A);
    }

    static BiquadCoeffs shelf (bool high, double fs, double f, double q, double gainDb)
    {
        const double A = std::pow (10.0, gainDb / 40.0), w = 2 * kPi * f / fs;
        const double c = std::cos (w), al = std::sin (w) / (2 * q), sA = 2 * std::sqrt (A) * al;
        if (high)
            return normalise (A * ((A + 1) + (A - 1) * c + sA), -2 * A * ((A - 1) + (A + 1) * c),
                              A * ((A + 1) + (A - 1) * c - sA), (A + 1) - (A - 1) * c + sA,
                              2 * ((A - 1) - (A + 1) * c), (A + 1) - (A - 1) * c - sA);
        return normalise (A * ((A + 1) - (A - 1) * c + sA), 2 * A * ((A - 1) - (A + 1) * c),
                          A * ((A + 1) - (A - 1) * c - sA), (A + 1) + (A - 1) * c + sA,
                          -2 * ((A - 1) + (A + 1) * c), (A + 1) + (A - 1) * c - sA);
    }
};

// Biquad with independent state for up to kMaxCh channels.
struct Biquad
{
    static constexpr int kMaxCh = 2;
    BiquadCoeffs k;
    double z1[kMaxCh] {}, z2[kMaxCh] {};

    void reset() { for (int c = 0; c < kMaxCh; ++c) z1[c] = z2[c] = 0; }

    inline double process (int ch, double x)
    {
        const double y = k.b0 * x + z1[ch];
        z1[ch] = k.b1 * x - k.a1 * y + z2[ch];
        z2[ch] = k.b2 * x - k.a2 * y;
        return y;
    }
};
} // namespace apex
