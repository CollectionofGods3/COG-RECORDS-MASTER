#include "../Source/dsp/PitchAnalysis.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <random>

static void require (bool ok, const char* message)
{
    if (! ok) { std::fprintf (stderr, "FAIL: %s\n", message); std::exit (1); }
}

int main()
{
    constexpr double pi = 3.14159265358979323846;
    for (double rate : { 16000.0, 44100.0, 48000.0, 96000.0 })
    {
        for (double frequency : { 80.0, 110.0, 220.0, 440.0, 880.0 })
        {
            std::vector<float> frame (static_cast<std::size_t> (rate * .07));
            for (std::size_t i = 0; i < frame.size(); ++i)
                frame[i] = static_cast<float> (.2 * std::sin (2 * pi * frequency * i / rate)
                                             + .05 * std::sin (4 * pi * frequency * i / rate));
            const auto estimate = apex::pitch::estimateMonophonic (frame.data(), frame.size(), rate);
            const double cents = estimate.voiced ? 1200 * std::log2 (estimate.hz / frequency) : 10000;
            if (std::abs (cents) >= 12) std::fprintf (stderr, "%.0fHz at %.0fHz: voiced %d, %.2fHz, %.1f cents\n", frequency, rate, estimate.voiced, estimate.hz, cents);
            require (estimate.voiced && std::abs (cents) < 12 && estimate.confidence > .88, "sine pitch estimate");
        }
    }
    std::vector<float> frame (4800, 0);
    require (! apex::pitch::estimateMonophonic (frame.data(), frame.size(), 48000).voiced, "silence marked voiced");
    std::mt19937 rng (1234);
    std::uniform_real_distribution<float> noise (-.1f, .1f);
    for (auto& sample : frame) sample = noise (rng);
    require (! apex::pitch::estimateMonophonic (frame.data(), frame.size(), 48000).voiced, "noise marked voiced");
    frame[10] = std::numeric_limits<float>::quiet_NaN();
    require (! apex::pitch::estimateMonophonic (frame.data(), frame.size(), 48000).voiced, "nonfinite input accepted");
    apex::pitch::Estimate e { true, 440 * std::pow (2.0, 30.0 / 1200.0), .99, .2 };
    const auto suggestion = apex::pitch::suggestNote (e, 1U << 9);
    require (suggestion.available && suggestion.midiNote == 69 && std::abs (suggestion.cents + 30) < .01, "wrong pitch suggestion");
    require (! apex::pitch::suggestNote (e, 1U << 0).available, "distant note accepted");
    require (! apex::pitch::suggestNote (e, 0).available, "empty key accepted");
    e.confidence = .2;
    require (! apex::pitch::suggestNote (e, 1U << 9).available, "low-confidence pitch accepted");
    std::puts ("Experimental monophonic pitch analysis tests passed");
}
