#pragma once
// Experimental key-aware vocal tuner for the prototype. It is NOT a
// machine-learning pitch corrector and does not separate overlapping notes:
// it analyses a monophonic (mid) signal, measures how far the dominant notes
// sit from a caller-supplied 12-bit scale mask, and applies one coherent
// correction equal to the median deviation when enough segments agree.
// Per-note edits, formant preservation and vibrato modelling are out of
// scope. The correction is a difference signal (shifted - analysis), so the
// unshifted leak of the phase vocoder is cancelled by subtraction; a single
// shift pass keeps that leak phase-aligned with the analysis signal.
// Digital clipping is prevented by a sample-peak guard (<= 0.999 full
// scale); the caller must re-measure true peak and loudness afterwards.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string>
#include <vector>

#include "PitchAnalysis.h"
#include "VocalSeparation.h"
#include <signalsmith-stretch/signalsmith-stretch.h>

namespace apex::treatment
{
struct TreatmentConfig
{
    bool enabled = false;              // off unless the UI switches it on
    unsigned scaleMask = 0xfffU;       // 12-bit pitch-class mask, default chromatic
    float strength = 1.f;              // 0 disables; 1 = full median correction
};

struct TreatmentStats
{
    bool applied = false;
    bool cancelled = false;
    bool scaledDown = false;           // peak guard reduced the correction
    std::string message;
    int segments = 0;                  // analysis windows iterated
    int correctedSegments = 0;         // windows whose in-key estimate fed the median
    int failedSegments = 0;            // voiced windows outside the chosen key
    double medianCents = 0;            // median deviation fed to the shifter
    float peakGain = 1.f;              // final gain after the peak guard
    float deltaPeak = 0;               // max |applied correction| per sample
    float fullPeak = 0;                // sample peak with gain 1
    float tunedPeak = 0;               // sample peak of the shifted signal
    int tunedPeakIndex = -1;           // where that peak occurs
};

// Modifies 1-2 channels in place. On any rejection, cancellation or
// "nothing to correct" outcome the buffer is left bit-identical. The returned
// stats always carry a human-readable message.
inline TreatmentStats applyVocalTreatment (float* const* channels, int numChannels,
                                           std::size_t length, double sampleRate,
                                           const TreatmentConfig& config,
                                           const std::atomic<bool>* cancel = nullptr)
{
    TreatmentStats stats;
    auto reject = [&] (std::string message, bool wasCancelled = false) {
        stats.applied = false;
        stats.cancelled = wasCancelled;
        stats.message = std::move (message);
        return stats;
    };

    if (channels == nullptr || numChannels < 1 || numChannels > 2 || length == 0)
        return reject ("invalid buffer");
    for (int c = 0; c < numChannels; ++c)
        if (channels[c] == nullptr) return reject ("invalid channel");
    if (! config.enabled) return reject ("vocal treatment disabled");
    if (cancel != nullptr && cancel->load ()) return reject ("cancelled", true);
    if (! std::isfinite (config.strength) || config.strength <= 0.f)
        return reject ("zero strength");
    if (! std::isfinite (sampleRate) || sampleRate < 8000.0 || sampleRate > 384000.0)
        return reject ("unsupported sample rate");
    const std::size_t frame = static_cast<std::size_t> (std::ceil (sampleRate * 0.06));
    if (length < static_cast<std::size_t> (sampleRate * 0.1) || length < frame)
        return reject ("buffer too short for analysis");
    if (length > static_cast<std::size_t> (std::numeric_limits<int>::max ()))
        return reject ("buffer too long for pitch shift");

    double energy = 0;
    for (std::size_t i = 0; i < length; ++i)
        for (int c = 0; c < numChannels; ++c) energy += double (channels[c][i]) * channels[c][i];
    if (! std::isfinite (energy) || energy <= 0.0)
        return reject ("silent or non-finite input");

    // 1) Mono analysis buffer = channel mean (one shared correction).
    std::vector<float> focus (length);
    for (std::size_t i = 0; i < length; ++i)
    {
        double m = 0;
        for (int c = 0; c < numChannels; ++c) m += channels[c][i];
        focus[i] = static_cast<float> (m / numChannels);
        if (! std::isfinite (focus[i])) return reject ("silent or non-finite input");
    }

    // 2) One 60 ms estimate per 10 ms hop, cached; segments then aggregate
    // up to 64 hops (~640 ms) starting every 10 hops (~100 ms).
    const std::size_t hop = std::max<std::size_t> (1, static_cast<std::size_t> (sampleRate * 0.01));
    std::vector<apex::pitch::Estimate> estimates;
    for (std::size_t cursor = 0; cursor + frame <= length; cursor += hop)
        estimates.push_back (apex::pitch::estimateMonophonic (focus.data () + cursor, frame, sampleRate));

    std::vector<double> segmentCents;
    for (std::size_t k = 0; k < estimates.size (); k += 10)
    {
        if (cancel != nullptr && cancel->load ()) return reject ("cancelled", true);
        ++stats.segments;
        std::vector<double> inKey;
        const std::size_t end = std::min (estimates.size (), k + 64);
        for (std::size_t j = k; j < end; ++j)
        {
            const auto& est = estimates[j];
            if (! est.voiced) continue;
            const auto suggestion = apex::pitch::suggestNote (est, config.scaleMask, 75.0);
            if (suggestion.available) inKey.push_back (suggestion.cents);
            else ++stats.failedSegments; // voiced but outside the chosen key
        }
        if (inKey.empty ()) continue;
        std::nth_element (inKey.begin (), inKey.begin () + (std::ptrdiff_t) (inKey.size () / 2), inKey.end ());
        segmentCents.push_back (inKey[inKey.size () / 2]);
    }

    if (segmentCents.empty ())
        return reject (stats.failedSegments > 0
                           ? "notes outside the chosen key were found; buffer unchanged"
                           : "no monophonic vocal segments found");
    std::nth_element (segmentCents.begin (),
                      segmentCents.begin () + (std::ptrdiff_t) (segmentCents.size () / 2),
                      segmentCents.end ());
    stats.medianCents = segmentCents[segmentCents.size () / 2];
    if (! std::isfinite (stats.medianCents)) return reject ("pitch estimate was not finite");
    if (std::abs (stats.medianCents) < 0.5)
        return reject ("already aligned to the key; buffer unchanged");

    // 3) One coherent shift of the whole analysis buffer. Fresh per-segment
    // instances were avoided deliberately: their shifted outputs carry
    // unrelated phase, so overlap-add cancelled the correction while the
    // unshifted leak (a shift smaller than the FFT bin width lets the original
    // partial through) stayed phase-locked to the input and survived. With one
    // instance the leak stays aligned with the focus and the subtraction below
    // removes it.
    std::vector<std::vector<float>> inBuf (1, focus), outBuf (1, std::vector<float> (length, 0.f));
    signalsmith::stretch::SignalsmithStretch<float> stretch (1234);
    stretch.presetDefault (1, static_cast<float> (sampleRate));
    stretch.setTransposeSemitones (static_cast<float> (stats.medianCents * config.strength / 100.0));
    if (! stretch.exact (inBuf, static_cast<int> (length), outBuf, static_cast<int> (length)))
        return reject ("pitch shift failed; buffer unchanged");
    if (cancel != nullptr && cancel->load ()) return reject ("cancelled", true);

    // exact() needs outputLatency() samples of warm-up at each end; those
    // samples are not a trustworthy shift, so no correction is built there.
    const std::size_t guard = static_cast<std::size_t> (std::max (0, stretch.outputLatency ()));
    if (length <= 2 * guard) return reject ("buffer too short for pitch shift");
    const std::size_t from = guard, to = length - guard;
    std::vector<float> delta (length, 0.f);
    for (std::size_t i = from; i < to; ++i)
    {
        const float d = outBuf[0][i] - focus[i];
        if (std::isfinite (d)) delta[i] = d;
    }

    // 4) Peak guard: never push the sample peak past digital full scale. A
    // phase-shifted replacement legitimately peaks differently from the mix,
    // so equality with the pre-treatment peak would be both too strict and the
    // wrong invariant; 0.999 keeps 24-bit integer writes unclipped, and the
    // caller re-measures true peak against the ceiling afterwards.
    float limit = 0;
    for (std::size_t i = 0; i < length; ++i)
        for (int c = 0; c < numChannels; ++c) limit = std::max (limit, std::abs (channels[c][i]));
    const float allowed = std::max (limit, 0.999f);
    auto peakWithGain = [&] (float gain) {
        float peak = 0;
        for (std::size_t i = 0; i < length; ++i)
        {
            const float added = gain * delta[i];
            for (int c = 0; c < numChannels; ++c)
                peak = std::max (peak, std::abs (channels[c][i] + added));
        }
        return peak;
    };
    for (std::size_t i = from; i < to; ++i)
    {
        const float t = std::abs (outBuf[0][i]);
        if (t > stats.tunedPeak) { stats.tunedPeak = t; stats.tunedPeakIndex = static_cast<int> (i); }
    }
    stats.fullPeak = peakWithGain (1.f);
    float gain = 1.f;
    if (stats.fullPeak > allowed)
    {
        float low = 0, high = 1;
        for (int it = 0; it < 12; ++it)
        {
            const float mid = 0.5f * (low + high);
            if (peakWithGain (mid) <= allowed) low = mid; else high = mid;
        }
        gain = low;
    }
    if (gain < 1.e-4f) return reject ("peak guard blocked the correction; buffer unchanged");
    stats.peakGain = gain;
    stats.scaledDown = gain < 0.9999f;

    // 5) Apply the shared delta to every channel.
    for (std::size_t i = 0; i < length; ++i)
    {
        const float added = gain * delta[i];
        for (int c = 0; c < numChannels; ++c) channels[c][i] += added;
        stats.deltaPeak = std::max (stats.deltaPeak, std::abs (added));
    }
    stats.applied = true;
    stats.correctedSegments = static_cast<int> (segmentCents.size ());
    stats.message = stats.scaledDown
                        ? "vocal treatment applied; correction reduced to avoid digital clipping"
                        : "vocal treatment applied";
    return stats;
}
} // namespace apex::treatment
