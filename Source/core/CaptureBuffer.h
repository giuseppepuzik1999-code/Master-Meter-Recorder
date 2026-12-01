#pragma once

#include <algorithm>
#include <cmath>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace mmr
{

/**
    Single-producer ring buffer that always holds the most recent N seconds of audio.

    - The audio thread is the only writer (push). It never allocates, never locks
      and never waits: it copies the block in (at most two memcpy per channel) and
      publishes the new write position with a release store.
    - Any other thread can read a range with read(). The reader never blocks the
      writer. Because the writer may overwrite old data while the reader copies,
      read() checks afterwards how much of the copied range is still valid and
      reports the samples that might have been overwritten (seqlock-style).
      The buffer keeps some slack beyond the longest clip so this does not happen
      in practice.
    - prepare() (re)allocates and must not run concurrently with push() or read().
      The plugin guards it with a mutex that the audio thread never touches.
*/
class CaptureBuffer
{
public:
    static constexpr int maxChannels = 2;

    /** Not real-time safe. Keeps the existing content if nothing changed. */
    void prepare (double sampleRate, int numChannels, double secondsToKeep)
    {
        numChannels = std::clamp (numChannels, 1, maxChannels);
        const auto newCapacity = static_cast<int64_t> (sampleRate * secondsToKeep) + 1;

        if (newCapacity == capacity && numChannels == channels && std::abs (sampleRate - rate.load()) < 1.0e-6)
            return;

        for (auto& ch : data)
            ch.reset();

        for (int c = 0; c < numChannels; ++c)
            data[(size_t) c].reset (new float[(size_t) newCapacity]()); // zeroed

        capacity = newCapacity;
        channels = numChannels;
        rate.store (sampleRate);
        written.store (0, std::memory_order_release);
    }

    /** Real-time safe. Called from the audio thread only. */
    void push (const float* const* input, int numInputChannels, int numSamples) noexcept
    {
        if (capacity <= 0 || numSamples <= 0 || numInputChannels <= 0)
            return;

        const auto pos = written.load (std::memory_order_relaxed);
        auto remaining = static_cast<int64_t> (numSamples);
        int64_t srcOffset = 0;

        // A block longer than the whole buffer: only the tail matters.
        if (remaining > capacity)
        {
            srcOffset = remaining - capacity;
            remaining = capacity;
        }

        auto writeIndex = (pos + srcOffset) % capacity;

        while (remaining > 0)
        {
            const auto chunk = std::min (remaining, capacity - writeIndex);

            for (int c = 0; c < channels; ++c)
            {
                // Mono input into a stereo buffer duplicates the channel.
                const auto* src = input[std::min (c, numInputChannels - 1)] + srcOffset;
                std::memcpy (data[(size_t) c].get() + writeIndex, src, (size_t) chunk * sizeof (float));
            }

            remaining -= chunk;
            srcOffset += chunk;
            writeIndex = 0;
        }

        written.store (pos + numSamples, std::memory_order_release);
    }

    /** Total number of samples ever pushed (per channel). */
    int64_t getTotalWritten() const noexcept { return written.load (std::memory_order_acquire); }
    int64_t getCapacity() const noexcept     { return capacity; }
    int getNumChannels() const noexcept      { return channels; }
    double getSampleRate() const noexcept    { return rate.load(); }

    /** Number of samples that can currently be read (up to the capacity). */
    int64_t getNumAvailable() const noexcept { return std::min (getTotalWritten(), capacity); }

    /**
        Copies samples [start, start + numSamples) (absolute positions) into dest,
        one pointer per channel (getNumChannels() of them).

        Returns how many samples at the beginning of dest are invalid because they
        were overwritten before or during the copy (normally 0). Those samples are
        zeroed.
    */
    int64_t read (int64_t start, int64_t numSamples, float* const* dest) const noexcept
    {
        if (capacity <= 0 || numSamples <= 0)
            return 0;

        for (int64_t done = 0; done < numSamples;)
        {
            const auto index = (start + done) % capacity;
            const auto chunk = std::min (numSamples - done, capacity - index);

            for (int c = 0; c < channels; ++c)
                std::memcpy (dest[c] + done, data[(size_t) c].get() + index, (size_t) chunk * sizeof (float));

            done += chunk;
        }

        // Make sure the copies above are complete before checking the writer again.
        std::atomic_thread_fence (std::memory_order_acquire);
        const auto oldestValid = written.load (std::memory_order_relaxed) - capacity;
        const auto invalid = std::clamp (oldestValid - start, (int64_t) 0, numSamples);

        for (int c = 0; c < channels; ++c)
            std::fill (dest[c], dest[c] + invalid, 0.0f);

        return invalid;
    }

private:
    std::unique_ptr<float[]> data[maxChannels];
    int64_t capacity = 0;
    int channels = 0;
    std::atomic<double> rate { 0.0 };
    std::atomic<int64_t> written { 0 };
};

} // namespace mmr
