#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>

namespace mmr
{

/**
    Lock-free history of short waveform summaries ("bins") for drawing.

    The audio thread reduces every few milliseconds of audio to one bin
    (min and max over both channels, and the RMS) and appends
    it to a ring. The GUI reads bins without ever blocking the audio thread.
    Each value is a relaxed atomic, so a bin that gets overwritten while the
    GUI reads it can at worst be drawn slightly wrong for one frame.
*/
class PeakHistory
{
public:
    struct Bin
    {
        float min = 0.0f, max = 0.0f, rms = 0.0f;
    };

    /** Not real-time safe. */
    void prepare (double sampleRate, double binSeconds, double secondsToKeep)
    {
        const auto newBinSize = std::max (1, static_cast<int> (std::lround (sampleRate * binSeconds)));
        const auto newCapacity = static_cast<int64_t> (secondsToKeep * sampleRate / newBinSize) + 2;

        if (newBinSize == binSize && newCapacity == capacity)
            return;

        mins.reset (new std::atomic<float>[(size_t) newCapacity]);
        maxs.reset (new std::atomic<float>[(size_t) newCapacity]);
        rmss.reset (new std::atomic<float>[(size_t) newCapacity]);

        for (int64_t i = 0; i < newCapacity; ++i)
        {
            mins[(size_t) i].store (0.0f, std::memory_order_relaxed);
            maxs[(size_t) i].store (0.0f, std::memory_order_relaxed);
            rmss[(size_t) i].store (0.0f, std::memory_order_relaxed);
        }

        binSize = newBinSize;
        capacity = newCapacity;
        binDuration = newBinSize / sampleRate;
        resetAccumulator();
        written.store (0, std::memory_order_release);
    }

    /** Real-time safe. Audio thread only. */
    void push (const float* const* input, int numChannels, int numSamples) noexcept
    {
        if (capacity <= 0 || numChannels <= 0)
            return;

        const auto* left = input[0];
        const auto* right = input[std::min (1, numChannels - 1)];

        for (int i = 0; i < numSamples; ++i)
        {
            // Envelope over both channels (a mid sum would hide out-of-phase content).
            const auto l = left[i], r = right[i];
            accMin = std::min (accMin, std::min (l, r));
            accMax = std::max (accMax, std::max (l, r));
            accSumSq += 0.5 * (static_cast<double> (l) * l + static_cast<double> (r) * r);

            if (++accCount == binSize)
            {
                const auto pos = written.load (std::memory_order_relaxed);
                const auto index = static_cast<size_t> (pos % capacity);
                mins[index].store (accMin, std::memory_order_relaxed);
                maxs[index].store (accMax, std::memory_order_relaxed);
                rmss[index].store (static_cast<float> (std::sqrt (accSumSq / binSize)), std::memory_order_relaxed);
                written.store (pos + 1, std::memory_order_release);
                resetAccumulator();
            }
        }
    }

    /** Total bins ever written. */
    int64_t getNumWritten() const noexcept { return written.load (std::memory_order_acquire); }
    int64_t getCapacity() const noexcept   { return capacity; }
    double getBinDuration() const noexcept { return binDuration; }

    /** Reads one bin by absolute index. Returns an empty bin if it is no longer (or not yet) stored. */
    Bin getBin (int64_t index) const noexcept
    {
        const auto total = getNumWritten();

        if (capacity <= 0 || index < 0 || index >= total || index < total - capacity + 1)
            return {};

        const auto i = static_cast<size_t> (index % capacity);
        return { mins[i].load (std::memory_order_relaxed),
                 maxs[i].load (std::memory_order_relaxed),
                 rmss[i].load (std::memory_order_relaxed) };
    }

private:
    void resetAccumulator() noexcept
    {
        accMin = 1.0e9f;
        accMax = -1.0e9f;
        accSumSq = 0.0;
        accCount = 0;
    }

    std::unique_ptr<std::atomic<float>[]> mins, maxs, rmss;
    int64_t capacity = 0;
    int binSize = 0;
    double binDuration = 0.0;
    std::atomic<int64_t> written { 0 };

    // Audio-thread-only accumulator state
    float accMin = 1.0e9f, accMax = -1.0e9f;
    double accSumSq = 0.0;
    int accCount = 0;
};

} // namespace mmr
