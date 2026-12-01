#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <vector>

namespace mmr
{

/**
    Offline, high-quality sample rate converter (Kaiser-windowed sinc).

    Used only on the export thread, never on the audio thread. When the target
    rate is lower than the source rate, the filter cutoff is lowered accordingly,
    so downsampling is properly anti-aliased.

    Quality: 32 zero crossings per side, Kaiser beta 9 (roughly 90 dB stopband),
    passband up to about 95 % of the lower Nyquist frequency.
*/
class Resampler
{
public:
    Resampler (double sourceRate, double targetRate)
        : inRate (sourceRate), outRate (targetRate)
    {
        const auto ratio = outRate / inRate;
        cutoff = std::min (1.0, ratio) * 0.95;                // relative to source Nyquist
        halfWidth = zeroCrossings / cutoff;                    // in source samples
        buildTable();
    }

    static int64_t getOutputLength (int64_t inputLength, double sourceRate, double targetRate)
    {
        return static_cast<int64_t> (std::floor (static_cast<double> (inputLength) * targetRate / sourceRate));
    }

    /**
        Resamples one channel. The progress callback receives 0..1 and may return
        false to cancel (then this returns false).
    */
    bool process (const float* input, int64_t inputLength, std::vector<float>& output,
                  const std::function<bool (double)>& progress = {}) const
    {
        const auto outLength = getOutputLength (inputLength, inRate, outRate);
        output.assign ((size_t) std::max<int64_t> (outLength, 0), 0.0f);

        const auto step = inRate / outRate;
        const auto taps = static_cast<int64_t> (std::ceil (halfWidth));

        for (int64_t n = 0; n < outLength; ++n)
        {
            if (progress && (n & 0xffff) == 0 && ! progress (static_cast<double> (n) / static_cast<double> (outLength)))
                return false;

            const auto t = static_cast<double> (n) * step;
            const auto centre = static_cast<int64_t> (std::floor (t));
            const auto first = std::max<int64_t> (centre - taps + 1, 0);
            const auto last  = std::min<int64_t> (centre + taps, inputLength - 1);

            double sum = 0.0;

            for (auto k = first; k <= last; ++k)
                sum += static_cast<double> (input[k]) * kernel (t - static_cast<double> (k));

            output[(size_t) n] = static_cast<float> (sum);
        }

        if (progress)
            progress (1.0);

        return true;
    }

private:
    static constexpr double zeroCrossings = 32.0;
    static constexpr double beta = 9.0;
    static constexpr int tableResolution = 512; // table points per source sample

    static double besselI0 (double x)
    {
        double sum = 1.0, term = 1.0;

        for (int k = 1; k < 50; ++k)
        {
            term *= (x / (2.0 * k)) * (x / (2.0 * k));
            sum += term;

            if (term < sum * 1.0e-12)
                break;
        }

        return sum;
    }

    void buildTable()
    {
        constexpr double pi = 3.14159265358979323846;
        const auto size = static_cast<size_t> (std::ceil (halfWidth * tableResolution)) + 2;
        table.resize (size);
        const auto norm = besselI0 (beta);

        for (size_t i = 0; i < size; ++i)
        {
            const auto x = static_cast<double> (i) / tableResolution; // distance in source samples
            const auto rel = x / halfWidth;

            if (rel >= 1.0)
            {
                table[i] = 0.0;
                continue;
            }

            const auto arg = pi * cutoff * x;
            const auto sinc = i == 0 ? 1.0 : std::sin (arg) / arg;
            const auto window = besselI0 (beta * std::sqrt (1.0 - rel * rel)) / norm;
            table[i] = cutoff * sinc * window;
        }
    }

    double kernel (double x) const noexcept
    {
        x = std::abs (x) * tableResolution;
        const auto i = static_cast<size_t> (x);

        if (i + 1 >= table.size())
            return 0.0;

        const auto frac = x - static_cast<double> (i);
        return table[i] + frac * (table[i + 1] - table[i]);
    }

    double inRate, outRate, cutoff, halfWidth;
    std::vector<double> table;
};

/** Triangular (TPDF) dither of +-1 LSB, used before reducing to 16 bit. */
class TpdfDither
{
public:
    explicit TpdfDither (int bits, uint32_t seed = 0x12345678u)
        : lsb (1.0f / static_cast<float> (1u << (bits - 1))), state (seed) {}

    void apply (float* data, int64_t numSamples) noexcept
    {
        for (int64_t i = 0; i < numSamples; ++i)
            data[i] += (next() - next()) * lsb;
    }

private:
    float next() noexcept
    {
        state = state * 1664525u + 1013904223u;
        return static_cast<float> (state >> 8) * (1.0f / 16777216.0f);
    }

    float lsb;
    uint32_t state;
};

} // namespace mmr
