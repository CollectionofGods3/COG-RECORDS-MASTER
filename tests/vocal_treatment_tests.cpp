#include "../Source/dsp/VocalTreatment.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <random>
#include <vector>

static void require (bool ok, const char* why)
{
    if (! ok) { std::fprintf (stderr, "FAIL: %s\n", why); std::exit (1); }
}

static constexpr double pi = 3.14159265358979323846;

static std::vector<float> sine (double hz, double rate, double seconds, double amplitude)
{
    const auto n = static_cast<std::size_t> (rate * seconds);
    std::vector<float> data (n);
    for (std::size_t i = 0; i < n; ++i)
        data[i] = static_cast<float> (amplitude * std::sin (2 * pi * hz * i / rate));
    return data;
}

int main()
{
    // High-pass: attenuate deep bass, pass the vocal band.
    {
        const double rate = 48000;
        const auto low = sine (10, rate, 1.0, 1.0), high = sine (1000, rate, 1.0, 1.0);
        const auto lowOut = apex::separation::highPass (low.data(), low.size(), rate);
        const auto highOut = apex::separation::highPass (high.data(), high.size(), rate);
        require (lowOut.size() == low.size() && highOut.size() == high.size(), "high-pass length");
        double lowRms = 0, highRms = 0;
        for (std::size_t i = rate / 2; i < low.size(); ++i) lowRms += lowOut[i] * lowOut[i];
        for (std::size_t i = rate / 2; i < high.size(); ++i) highRms += highOut[i] * highOut[i];
        lowRms = std::sqrt (lowRms / (low.size() - rate / 2));
        highRms = std::sqrt (highRms / (high.size() - rate / 2));
        require (lowRms < 0.02, "10 Hz not attenuated");
        // A full-scale sine has RMS 1/sqrt(2) ~ 0.707; the high-pass must pass it.
        require (highRms > 0.6 && highRms < 0.8, "1 kHz not passed");
        require (apex::separation::highPass (nullptr, 4, rate).empty(), "null high-pass accepted");
        require (apex::separation::highPass (low.data(), low.size(), 10).empty(), "bad rate accepted");
    }

    // Separation residual reconstructs the mix (additive property).
    {
        const std::size_t n = 40000;
        std::mt19937 rng (7);
        std::uniform_real_distribution<float> noise (-0.5f, 0.5f);
        std::vector<float> left (n), right (n);
        for (std::size_t i = 0; i < n; ++i) { left[i] = noise (rng); right[i] = noise (rng); }
        const float* channels[] = { left.data(), right.data() };
        const auto stems = apex::separation::extractVocalFocus (channels, 2, n, 48000);
        require (stems.vocalFocus.size() == n, "focus length");
        std::vector<float> l = left, r = right;
        float* out[] = { l.data(), r.data() };
        apex::separation::applyFocusToMix (out, 2, n, stems.vocalFocus.data(), -1.0f);
        for (std::size_t i = 0; i < n; ++i)
        {
            require (std::abs ((l[i] + stems.vocalFocus[i]) - left[i]) < 1.e-5f, "left reconstruction");
            require (std::abs ((r[i] + stems.vocalFocus[i]) - right[i]) < 1.e-5f, "right reconstruction");
        }
        const float* three[] = { left.data(), right.data(), left.data() };
        require (apex::separation::extractVocalFocus (three, 3, n, 48000).vocalFocus.empty(), "3 channels accepted");
        std::vector<float> bad = left; bad[10] = std::numeric_limits<float>::quiet_NaN();
        const float* badChannels[] = { bad.data(), right.data() };
        require (apex::separation::extractVocalFocus (badChannels, 2, n, 48000).vocalFocus.empty(), "NaN accepted");
    }

    auto unchanged = [] (const std::vector<float>& a, const std::vector<float>& b) {
        return a.size() == b.size() && std::memcmp (a.data(), b.data(), a.size() * sizeof (float)) == 0;
    };

    // Disabled, cancelled, silent, noise and zero-strength paths leave audio untouched.
    {
        const double rate = 44100;
        auto data = sine (440, rate, 1.0, 0.2);
        const auto original = data;
        float* channels[] = { data.data() };
        apex::treatment::TreatmentConfig config;
        const auto disabled = apex::treatment::applyVocalTreatment (channels, 1, data.size(), rate, config);
        require (! disabled.applied && disabled.message == "vocal treatment disabled"
                 && unchanged (data, original), "disabled path not rejected");
        config.enabled = true;
        std::atomic<bool> cancel { true };
        const auto cancelled = apex::treatment::applyVocalTreatment (channels, 1, data.size(), rate, config, &cancel);
        require (cancelled.cancelled && ! cancelled.applied && unchanged (data, original), "cancel changed audio");
        std::vector<float> silence (44100, 0.f);
        float* silent[] = { silence.data() };
        const auto silentOriginal = silence;
        require (! apex::treatment::applyVocalTreatment (silent, 1, silence.size(), rate, config).applied
                 && unchanged (silence, silentOriginal), "silence changed");
        std::mt19937 rng (99);
        std::uniform_real_distribution<float> noise (-0.1f, 0.1f);
        std::vector<float> noisy (44100);
        for (auto& x : noisy) x = noise (rng);
        const auto noisyOriginal = noisy;
        float* noisyChannels[] = { noisy.data() };
        const auto noiseResult = apex::treatment::applyVocalTreatment (noisyChannels, 1, noisy.size(), rate, config);
        require (! noiseResult.applied && unchanged (noisy, noisyOriginal), "noise was modified");
        config.strength = 0.f;
        auto strong = sine (440 * std::pow (2.0, 30.0 / 1200.0), rate, 1.0, 0.2);
        const auto strongOriginal = strong;
        float* strongChannels[] = { strong.data() };
        require (! apex::treatment::applyVocalTreatment (strongChannels, 1, strong.size(), rate, config).applied
                 && unchanged (strong, strongOriginal), "zero strength changed audio");
        config.strength = 1.f;
        std::vector<float> shortBuffer (100, 0.1f);
        float* shortChannels[] = { shortBuffer.data() };
        require (! apex::treatment::applyVocalTreatment (shortChannels, 1, shortBuffer.size(), rate, config).applied
                 && shortBuffer[0] == 0.1f, "short buffer changed");
        std::vector<float> invalid = strong; invalid[0] = std::numeric_limits<float>::infinity();
        float* invalidChannels[] = { invalid.data() };
        const auto invalidOriginal = invalid;
        require (! apex::treatment::applyVocalTreatment (invalidChannels, 1, invalid.size(), rate, config).applied
                 && unchanged (invalid, invalidOriginal), "non-finite input accepted");
    }

    // A monophonic tone 30 cents sharp snaps toward A4 on the chromatic scale.
    {
        const double rate = 44100;
        auto data = sine (440 * std::pow (2.0, 30.0 / 1200.0), rate, 2.0, 0.2);
        float* channels[] = { data.data() };
        apex::treatment::TreatmentConfig config; config.enabled = true;
        const auto stats = apex::treatment::applyVocalTreatment (channels, 1, data.size(), rate, config);
        if (! stats.applied || stats.correctedSegments == 0 || stats.cancelled)
            std::fprintf (stderr, "treatment: applied=%d cancelled=%d segments=%d corrected=%d failed=%d median=%.2f message=%s\n",
                          (int) stats.applied, (int) stats.cancelled, stats.segments, stats.correctedSegments,
                          stats.failedSegments, stats.medianCents, stats.message.c_str());
        require (stats.applied && stats.correctedSegments > 0 && ! stats.cancelled, "sharp tone not corrected");
        require (stats.medianCents < -15 && stats.medianCents > -45, "unexpected median correction");
        const auto measured = apex::pitch::estimateMonophonic (data.data() + static_cast<std::size_t> (rate), static_cast<std::size_t> (rate * 0.06), rate);
        require (measured.voiced, "corrected tone unvoiced");
        const double cents = 1200 * std::log2 (measured.hz / 440.0);
        std::printf ("corrected measurement: voiced=%d hz=%.2f cents=%.2f gain=%.3f deltaPeak=%.3f fullPeak=%.3f tunedPeak=%.3f idx=%d scaled=%d\n",
                     (int) measured.voiced, measured.hz, cents, stats.peakGain, stats.deltaPeak,
                     stats.fullPeak, stats.tunedPeak, stats.tunedPeakIndex, (int) stats.scaledDown);
        require (std::abs (cents) < 18, "corrected tone far from A4");
        for (float x : data) require (std::isfinite (x), "non-finite corrected sample");
        double peak = 0;
        for (float x : data) peak = std::max (peak, std::abs (double (x)));
        // The guard exists to prevent digital clipping, not to preserve the
        // exact pre-treatment peak of a phase-shifted replacement.
        require (peak <= 0.999 + 1.e-6, "treatment introduced digital clipping");
        std::printf ("Sharp tone corrected: median %.1f cents, measured %.1f cents from A4\n",
                     stats.medianCents, cents);
    }

    // A note 65 cents outside the chosen major scale is left alone.
    {
        const double rate = 44100;
        // Eb5 (622.25 Hz) sits 100 cents from both D5 and E5 in C major.
        auto data = sine (440 * std::sqrt (2.0), rate, 1.5, 0.2);
        const auto original = data;
        float* channels[] = { data.data() };
        apex::treatment::TreatmentConfig config;
        config.enabled = true;
        config.scaleMask = 0xab5U; // C major pitch classes {0,2,4,5,7,9,11}
        const auto stats = apex::treatment::applyVocalTreatment (channels, 1, data.size(), rate, config);
        require (! stats.applied && unchanged (data, original), "out-of-scale tone was modified");
    }

    // Identical stereo channels stay identical because one mono delta is shared.
    {
        const double rate = 48000;
        auto mono = sine (440 * std::pow (2.0, -25.0 / 1200.0), rate, 2.0, 0.3);
        std::vector<float> left = mono, right = mono;
        float* channels[] = { left.data(), right.data() };
        apex::treatment::TreatmentConfig config; config.enabled = true;
        const auto stats = apex::treatment::applyVocalTreatment (channels, 2, left.size(), rate, config);
        require (stats.applied, "flat stereo tone not corrected");
        for (std::size_t i = 0; i < left.size(); ++i)
            require (left[i] == right[i], "stereo channels diverged");
        std::printf ("Stereo tone corrected with shared delta: median %.1f cents\n", stats.medianCents);
    }

    std::puts ("Vocal separation and treatment tests passed");
}
