#include "../Source/dsp/PitchAnalysis.h"
#include "../third_party/signalsmith-stretch/include/signalsmith-stretch/signalsmith-stretch.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

static void require (bool ok, const char* why)
{
    if (! ok) { std::fprintf (stderr, "FAIL: %s\n", why); std::exit (1); }
}
int main()
{
    constexpr int rate = 44100, length = rate * 2;
    constexpr double pi = 3.14159265358979323846;
    std::vector<std::vector<float>> in (2, std::vector<float> (length)), out = in;
    for (int i = 0; i < length; ++i)
        in[0][i] = in[1][i] = float (.2 * std::sin (2 * pi * 440 * i / rate));
    signalsmith::stretch::SignalsmithStretch<float> stretch (1234);
    stretch.presetDefault (2, rate);
    stretch.setTransposeSemitones (1.0f);
    require (stretch.exact (in, length, out, length), "fixed length pitch shift failed");
    for (const auto& channel : out)
        for (float x : channel) require (std::isfinite (x), "nonfinite output");
    const auto measured = apex::pitch::estimateMonophonic (out[0].data() + rate, rate / 4, rate);
    const double target = 440 * std::pow (2.0, 1.0 / 12);
    require (measured.voiced && std::abs (1200 * std::log2 (measured.hz / target)) < 20,
             "pitch shift did not reach expected test tone");
    double mismatch = 0;
    for (int i = 0; i < length; ++i) mismatch = std::max (mismatch, std::abs (double (out[0][i] - out[1][i])));
    std::printf ("channel maximum difference: %.9f\n", mismatch);
    // The processor's per-channel spectral state is not bit-identical. This is
    // a synthetic sanity threshold, not a stereo-imaging quality guarantee.
    require (mismatch < 1.e-3, "unexpectedly large difference between identical channels");
    std::printf ("Synthetic pitch shift: %.2f Hz (expected %.2f Hz), same length, finite stereo\n", measured.hz, target);
    // One stationary, monophonic test note deliberately 30 cents sharp.
    // This is not a vocal tuner: no note segmentation, harmony handling, or
    // confidence calibration has been validated on real separated audio.
    const double sharpHz = 440 * std::pow (2.0, 30.0 / 1200);
    for (int i = 0; i < length; ++i)
        in[0][i] = in[1][i] = float (.2 * std::sin (2 * pi * sharpHz * i / rate));
    const auto detected = apex::pitch::estimateMonophonic (in[0].data() + rate, rate / 4, rate);
    const auto plan = apex::pitch::suggestNote (detected, 1U << 9);
    require (plan.available && plan.cents < -20 && plan.cents > -40, "wrong detected correction");
    signalsmith::stretch::SignalsmithStretch<float> corrector (1234);
    corrector.presetDefault (2, rate);
    corrector.setTransposeSemitones (static_cast<float> (plan.cents / 100));
    require (corrector.exact (in, length, out, length), "fixed correction failed");
    const auto corrected = apex::pitch::estimateMonophonic (out[0].data() + rate, rate / 4, rate);
    require (corrected.voiced && std::abs (1200 * std::log2 (corrected.hz / 440)) < 20,
             "synthetic correction did not approach intended note");
    std::printf ("Synthetic correction: %.2f Hz -> %.2f Hz; planned %.1f cents\n",
                 detected.hz, corrected.hz, plan.cents);
}
