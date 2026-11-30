// Plain C++ tests for the real-time core (no JUCE needed).

#include "core/CaptureBuffer.h"
#include "core/PeakHistory.h"
#include "core/Resampler.h"

#include <cmath>
#include <cstdio>
#include <thread>
#include <vector>

static int failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (! (cond)) {                                                          \
            std::printf ("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);          \
            ++failures;                                                          \
        }                                                                        \
    } while (false)

static constexpr double pi = 3.14159265358979323846;

static void testCaptureWrapAround()
{
    mmr::CaptureBuffer buf;
    buf.prepare (1000.0, 2, 1.0); // capacity 1001

    std::vector<float> l (300), r (300);
    int64_t counter = 0;

    for (int block = 0; block < 10; ++block)
    {
        for (int i = 0; i < 300; ++i, ++counter)
        {
            l[(size_t) i] = (float) counter;
            r[(size_t) i] = (float) -counter;
        }

        const float* ch[] = { l.data(), r.data() };
        buf.push (ch, 2, 300);
    }

    CHECK (buf.getTotalWritten() == 3000);
    CHECK (buf.getNumAvailable() == buf.getCapacity());

    std::vector<float> ol (500), orr (500);
    float* dest[] = { ol.data(), orr.data() };
    const auto invalid = buf.read (2500, 500, dest);
    CHECK (invalid == 0);

    bool ok = true;
    for (int i = 0; i < 500; ++i)
        ok &= ol[(size_t) i] == (float) (2500 + i) && orr[(size_t) i] == (float) -(2500 + i);
    CHECK (ok);

    // Asking for data that is already gone reports it as invalid.
    const auto invalid2 = buf.read (1000, 500, dest);
    CHECK (invalid2 == 500); // all of it is gone
}

static void testCaptureMonoAndHugeBlock()
{
    mmr::CaptureBuffer buf;
    buf.prepare (100.0, 2, 1.0); // capacity 101

    std::vector<float> m (250);
    for (int i = 0; i < 250; ++i)
        m[(size_t) i] = (float) i;

    const float* ch[] = { m.data() };
    buf.push (ch, 1, 250); // mono into stereo, block larger than capacity

    std::vector<float> a (101), b (101);
    float* dest[] = { a.data(), b.data() };
    CHECK (buf.read (149, 101, dest) == 0);
    CHECK (a[0] == 149.0f && a[100] == 249.0f);
    CHECK (b[0] == 149.0f && b[100] == 249.0f);
}

static void testCaptureConcurrent()
{
    // Writer pushes a running counter, reader grabs the newest 2000 samples over and
    // over. Every sample reported as valid must match the counter exactly.
    mmr::CaptureBuffer buf;
    buf.prepare (48000.0, 1, 0.1); // small buffer to provoke overwrites
    std::atomic<bool> stop { false };

    std::thread writer ([&]
    {
        std::vector<float> block (64);
        int64_t counter = 0;

        while (! stop.load())
        {
            for (auto& s : block)
                s = (float) (counter++ % 1000000);

            const float* ch[] = { block.data() };
            buf.push (ch, 1, 64);
        }
    });

    std::vector<float> out (4000);
    float* dest[] = { out.data() };
    int corrupt = 0;

    for (int iter = 0; iter < 20000; ++iter)
    {
        const auto end = buf.getTotalWritten();
        const auto n = std::min<int64_t> (4000, end);
        const auto start = end - n;
        const auto invalid = buf.read (start, n, dest);

        for (auto i = invalid; i < n; ++i)
            if (out[(size_t) i] != (float) ((start + i) % 1000000))
                ++corrupt;
    }

    stop = true;
    writer.join();
    CHECK (corrupt == 0);
}

static void testPeakHistory()
{
    mmr::PeakHistory h;
    h.prepare (1000.0, 0.01, 1.0); // bin = 10 samples

    std::vector<float> l (95), r (95);
    for (int i = 0; i < 95; ++i)
    {
        l[(size_t) i] = (i % 10 == 3) ? 0.8f : 0.0f;
        r[(size_t) i] = (i % 10 == 3) ? 0.4f : -0.2f;
    }

    const float* ch[] = { l.data(), r.data() };
    h.push (ch, 2, 95);

    CHECK (h.getNumWritten() == 9);
    const auto bin = h.getBin (4);
    CHECK (std::abs (bin.max - 0.8f) < 1.0e-6f);
    CHECK (std::abs (bin.min + 0.2f) < 1.0e-6f);
    CHECK (h.getBin (9).max == 0.0f); // not written yet
}

static double toneAmplitude (const std::vector<float>& x, double freq, double rate)
{
    // Single-bin DFT over the steady middle part.
    const auto start = x.size() / 4, end = x.size() * 3 / 4;
    double re = 0.0, im = 0.0;

    for (auto i = start; i < end; ++i)
    {
        re += x[i] * std::cos (2.0 * pi * freq * (double) i / rate);
        im += x[i] * std::sin (2.0 * pi * freq * (double) i / rate);
    }

    return 2.0 * std::sqrt (re * re + im * im) / (double) (end - start);
}

static std::vector<float> sine (double freq, double rate, int n, double amp = 0.5)
{
    std::vector<float> x ((size_t) n);
    for (int i = 0; i < n; ++i)
        x[(size_t) i] = (float) (amp * std::sin (2.0 * pi * freq * i / rate));
    return x;
}

static void testResampler()
{
    {
        // 1 kHz at 48k -> 44.1k keeps its amplitude and frequency
        const auto in = sine (1000.0, 48000.0, 48000);
        std::vector<float> out;
        CHECK (mmr::Resampler (48000.0, 44100.0).process (in.data(), (int64_t) in.size(), out));
        CHECK (out.size() == 44100);
        const auto amp = toneAmplitude (out, 1000.0, 44100.0);
        std::printf ("  1 kHz 48k->44.1k amplitude %.5f (expect 0.5)\n", amp);
        CHECK (std::abs (amp - 0.5) < 0.005);
    }
    {
        // 23 kHz at 48k must not alias into the 44.1k output (would land at 21.1 kHz)
        const auto in = sine (23000.0, 48000.0, 48000);
        std::vector<float> out;
        mmr::Resampler (48000.0, 44100.0).process (in.data(), (int64_t) in.size(), out);
        const auto alias = toneAmplitude (out, 44100.0 - 23000.0, 44100.0);
        const auto db = 20.0 * std::log10 (alias / 0.5 + 1.0e-12);
        std::printf ("  alias rejection 23 kHz 48k->44.1k: %.1f dB\n", db);
        CHECK (db < -70.0);
    }
    {
        // upsampling 44.1k -> 96k keeps a 10 kHz tone
        const auto in = sine (10000.0, 44100.0, 44100);
        std::vector<float> out;
        mmr::Resampler (44100.0, 96000.0).process (in.data(), (int64_t) in.size(), out);
        const auto amp = toneAmplitude (out, 10000.0, 96000.0);
        std::printf ("  10 kHz 44.1k->96k amplitude %.5f (expect 0.5)\n", amp);
        CHECK (std::abs (amp - 0.5) < 0.005);
    }
}

static void testDither()
{
    std::vector<float> x (100000, 0.0f);
    mmr::TpdfDither (16).apply (x.data(), (int64_t) x.size());
    double maxAbs = 0.0, mean = 0.0;

    for (auto v : x)
    {
        maxAbs = std::max (maxAbs, (double) std::abs (v));
        mean += v;
    }

    mean /= (double) x.size();
    CHECK (maxAbs <= 2.0 / 32768.0);
    CHECK (std::abs (mean) < 1.0e-5);
}

int main()
{
    testCaptureWrapAround();
    testCaptureMonoAndHugeBlock();
    testCaptureConcurrent();
    testPeakHistory();
    testResampler();
    testDither();

    if (failures == 0)
        std::printf ("All tests passed\n");

    return failures == 0 ? 0 : 1;
}
