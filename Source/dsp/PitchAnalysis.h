#pragma once
// Experimental monophonic pitch analysis only. It does not separate vocals,
// process audio, correct pitch, or resolve overlapping lead/ad-lib notes.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

namespace apex::pitch
{
struct Estimate
{
    bool voiced = false;
    double hz = 0, confidence = 0, rms = 0;
};

// YIN-style periodicity estimate over 60 ms. Stereo callers must choose a
// suitable mono signal; mixed/overlapping notes violate the monophonic model.
// A box-filter decimator bounds CPU work, not a production-grade resampler.
inline Estimate estimateMonophonic (const float* input, std::size_t length, double sampleRate)
{
    Estimate out;
    if (input == nullptr || ! std::isfinite (sampleRate) || sampleRate < 8000 || sampleRate > 384000
        || length < static_cast<std::size_t> (std::ceil (sampleRate * .06))) return out;
    const int decimation = std::max (1, static_cast<int> (sampleRate / 10000.0));
    const double rate = sampleRate / decimation;
    const std::size_t used = static_cast<std::size_t> (std::ceil (sampleRate * .06));
    std::vector<double> x;
    x.reserve (used / static_cast<std::size_t> (decimation));
    double sumSq = 0;
    for (std::size_t i = 0; i + static_cast<std::size_t> (decimation) <= used; i += static_cast<std::size_t> (decimation))
    {
        double sample = 0;
        for (int k = 0; k < decimation; ++k)
        {
            const double v = input[i + static_cast<std::size_t> (k)];
            if (! std::isfinite (v)) return out;
            sample += v;
        }
        sample /= decimation;
        x.push_back (sample);
        sumSq += sample * sample;
    }
    if (x.empty()) return out;
    out.rms = std::sqrt (sumSq / x.size());
    if (out.rms < .003) return out;
    const int minLag = std::max (2, static_cast<int> (std::floor (rate / 1000.0)));
    const int maxLag = static_cast<int> (std::ceil (rate / 60.0));
    if (x.size() <= static_cast<std::size_t> (maxLag + 2)) return out;
    const int compare = static_cast<int> (x.size()) - maxLag - 1;
    std::vector<double> cmnd (static_cast<std::size_t> (maxLag + 2), 1.0);
    double running = 0;
    for (int lag = 1; lag <= maxLag + 1; ++lag)
    {
        double diff = 0;
        for (int i = 0; i < compare; ++i)
        {
            const double delta = x[static_cast<std::size_t> (i)] - x[static_cast<std::size_t> (i + lag)];
            diff += delta * delta;
        }
        running += diff;
        cmnd[static_cast<std::size_t> (lag)] = running > 1.e-20 ? diff * lag / running : 1.0;
    }
    int lag = minLag;
    for (; lag <= maxLag; ++lag)
    {
        if (cmnd[static_cast<std::size_t> (lag)] < .12)
        {
            while (lag < maxLag && cmnd[static_cast<std::size_t> (lag + 1)] < cmnd[static_cast<std::size_t> (lag)]) ++lag;
            break;
        }
    }
    if (lag > maxLag) return out;
    const double left = cmnd[static_cast<std::size_t> (lag - 1)], middle = cmnd[static_cast<std::size_t> (lag)], right = cmnd[static_cast<std::size_t> (lag + 1)];
    const double denom = left - 2 * middle + right;
    const double correction = std::abs (denom) > 1.e-12 ? std::clamp (.5 * (left - right) / denom, -.5, .5) : 0;
    const double hz = rate / (lag + correction);
    if (! std::isfinite (hz) || hz < 60 || hz > 1000) return out;
    out.hz = hz;
    out.confidence = std::clamp (1.0 - middle, 0.0, 1.0);
    out.voiced = true;
    return out;
}

struct Suggestion { bool available = false; double detectedHz = 0, targetHz = 0, cents = 0; int midiNote = 0; };

// Suggest a nearby note only with a caller-supplied 12-bit key/scale mask.
// A suggestion is not a command to alter audio; confidence/intent require review.
inline Suggestion suggestNote (const Estimate& estimate, unsigned scaleMask, double maxCents = 75.0)
{
    Suggestion out;
    if (! estimate.voiced || estimate.confidence < .88 || ! std::isfinite (estimate.hz) || estimate.hz <= 0
        || (scaleMask & 0xfffU) == 0 || ! std::isfinite (maxCents) || maxCents < 0 || maxCents > 100) return out;
    const double midi = 69 + 12 * std::log2 (estimate.hz / 440.0);
    if (! std::isfinite (midi) || midi < 0 || midi > 127) return out;
    double nearest = 1.e9;
    int selected = -1;
    for (int n = std::max (0, static_cast<int> (std::floor (midi)) - 12); n <= std::min (127, static_cast<int> (std::ceil (midi)) + 12); ++n)
    {
        if ((scaleMask & (1U << (n % 12))) == 0) continue;
        const double dist = std::abs (midi - n);
        if (dist < nearest) { nearest = dist; selected = n; }
    }
    if (selected < 0 || nearest * 100 > maxCents) return out;
    out.available = true;
    out.detectedHz = estimate.hz;
    out.targetHz = 440 * std::pow (2.0, (selected - 69) / 12.0);
    out.cents = (selected - midi) * 100.0;
    out.midiNote = selected;
    return out;
}
} // namespace apex::pitch
