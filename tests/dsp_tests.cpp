#include "../Source/dsp/LoudnessMeter.h"
#include "../Source/dsp/TruePeakLimiter.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <vector>

static std::atomic<bool> countAllocations { false };
static std::atomic<int> allocations { 0 };
void* operator new (std::size_t size)
{
    if (countAllocations.load()) ++allocations;
    if (void* p = std::malloc (size ? size : 1)) return p;
    throw std::bad_alloc();
}
void operator delete (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }

static void require (bool condition, const char* message)
{
    if (! condition) { std::fprintf (stderr, "FAIL: %s\n", message); std::exit (1); }
}

int main()
{
    // A peak in the interpolator's delayed tail must be included, but flushing
    // must not create additional loudness blocks.
    std::vector<float> tail (48000, 0.0f);
    for (int i = 47996; i < 48000; ++i)
        tail[(size_t) i] = (float) (0.8 * std::sin (2 * apex::kPi * 0.25 * i + apex::kPi / 4));
    apex::LoudnessMeter meter;
    meter.prepare (48000, 1);
    const float* read = tail.data();
    meter.process (&read, 1, (int) tail.size());
    const float before = meter.getTruePeakDb(), loudness = meter.getIntegrated();
    meter.finishTruePeak();
    require (meter.getTruePeakDb() > before + 2.0f, "end-of-stream inter-sample peak");
    require (meter.getIntegrated() == loudness, "peak flush must not alter loudness");
    const float after = meter.getTruePeakDb();
    meter.finishTruePeak();
    require (meter.getTruePeakDb() == after, "peak flush must be repeatable");
    meter.requestReset();
    allocations = 0; countAllocations = true;
    meter.process (&read, 1, 48000);
    countAllocations = false;
    require (allocations.load() == 0, "meter reset allocated during processing");

    for (int rate : { 44100, 48000, 96000 })
    {
        for (double release : { 1.0, 100.0, 1000.0 })
        {
            const int n = rate / 3;
            std::vector<float> a ((size_t) n), b;
            for (int i = 0; i < n; ++i)
                a[(size_t) i] = (float) ((i % 1200 < 80 ? 2.0 : 0.08) * std::sin (2 * apex::kPi * 0.247 * i + 0.7));
            b = a;
            apex::TruePeakLimiter whole, chunks;
            whole.prepare (rate, 1); chunks.prepare (rate, 1);
            whole.setCeilingDb (-1); chunks.setCeilingDb (-1);
            whole.setRelease (release); chunks.setRelease (release);
            float* p = a.data();
            allocations = 0; countAllocations = true;
            whole.process (&p, 1, n);
            countAllocations = false;
            require (allocations.load() == 0, "limiter allocated during processing");
            for (int offset = 0; offset < n; offset += 73)
            {
                p = b.data() + offset;
                chunks.process (&p, 1, std::min (73, n - offset));
            }
            require (a == b, "limiter output depends on block boundaries");
            apex::TruePeakInterpolator tp;
            double peak = 0;
            for (int i = 0; i < n + apex::TruePeakInterpolator::kTaps; ++i)
            {
                const double x = i < n ? a[(size_t) i] : 0;
                peak = std::max (peak, std::max (std::abs (x), tp.pushAndPeak (0, x)));
            }
            require (apex::gainToDb (peak) <= -0.85, "limiter output peak exceeds tolerance");
        }
    }
    std::puts ("DSP unit tests passed");
}
