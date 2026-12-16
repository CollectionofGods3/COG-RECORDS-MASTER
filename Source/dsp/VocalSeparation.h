#pragma once
// Experimental stereo center extraction, NOT machine-learning source separation.
// The "vocal focus" is the mid channel after a gentle high-pass; centered bass,
// kick and snare leakage remain, and side-panned vocals are treated as residual.
// It is intended only as the input to the monophonic tuner. Additive property:
// focus added to both residual channels reconstructs the original mix.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace apex::separation
{
struct Stems
{
    std::vector<float> vocalFocus; // mono, one sample per frame
    // residual is not stored: residualChannel[c][i] = mix[c][i] - vocalFocus[i]
};

// RBJ high-pass biquad (12 dB/oct) applied forward once over a whole buffer.
inline std::vector<float> highPass (const float* input, std::size_t length, double sampleRate,
                                    double frequency = 140.0)
{
    std::vector<float> output;
    if (input == nullptr || length == 0 || ! std::isfinite (sampleRate) || sampleRate < 8000
        || ! std::isfinite (frequency) || frequency <= 0 || frequency >= sampleRate * 0.45) return output;
    output.resize (length);
    const double w0 = 2.0 * 3.14159265358979323846 * frequency / sampleRate;
    const double cw = std::cos (w0), sw = std::sin (w0), alpha = sw / (2.0 * 0.7071067811865476);
    const double b0 = (1 + cw) / 2, b1 = -(1 + cw), b2 = (1 + cw) / 2;
    const double a0 = 1 + alpha, a1 = -2 * cw, a2 = 1 - alpha;
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    for (std::size_t i = 0; i < length; ++i)
    {
        const double x = std::isfinite (input[i]) ? input[i] : 0.0;
        const double y = (b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2) / a0;
        if (! std::isfinite (y)) return {};
        output[i] = static_cast<float> (y);
        x2 = x1; x1 = x; y2 = y1; y1 = y;
    }
    return output;
}

// Vocal focus from a 1- or 2-channel buffer. For stereo, mid = (L+R)/2 then
// high-passed; for mono the high-passed signal itself. Returns empty on invalid
// input or non-finite samples. Residual is implied, never stored twice.
inline Stems extractVocalFocus (const float* const* channels, int numChannels, std::size_t length,
                                double sampleRate)
{
    Stems stems;
    if (channels == nullptr || numChannels < 1 || numChannels > 2 || length == 0
        || ! std::isfinite (sampleRate) || sampleRate < 8000) return stems;
    std::vector<float> mid (length);
    for (std::size_t i = 0; i < length; ++i)
    {
        double value = 0;
        for (int c = 0; c < numChannels; ++c)
        {
            if (channels[c] == nullptr || ! std::isfinite (channels[c][i])) return stems;
            value += channels[c][i];
        }
        mid[i] = static_cast<float> (value / numChannels);
    }
    stems.vocalFocus = highPass (mid.data(), length, sampleRate);
    if (stems.vocalFocus.empty()) stems.vocalFocus.clear();
    return stems;
}

// residualChannel = mix - focus (same focus sample added to every channel).
inline void applyFocusToMix (float* const* channels, int numChannels, std::size_t length,
                             const float* focus, float sign)
{
    if (channels == nullptr || focus == nullptr) return;
    for (int c = 0; c < numChannels; ++c)
        if (channels[c] != nullptr)
            for (std::size_t i = 0; i < length; ++i) channels[c][i] += sign * focus[i];
}
} // namespace apex::separation
