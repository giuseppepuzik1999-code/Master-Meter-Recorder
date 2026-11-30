#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include <mutex>

#include "core/CaptureBuffer.h"

namespace mmr
{

/** Export settings offered in the UI. */
struct ExportFormat
{
    static constexpr double targetRates[] = { 0.0, 44100.0, 48000.0, 88200.0, 96000.0 }; // 0 = keep project rate
    static constexpr const char* targetRateNames[] = { "Original", "44.1 kHz", "48 kHz", "88.2 kHz", "96 kHz" };
    static constexpr int bitDepths[] = { 16, 24, 32 };
    static constexpr const char* bitDepthNames[] = { "16 bit", "24 bit", "32 bit float" };
    static constexpr int clipMinutes[] = { 1, 2, 5 };
};

/**
    Grabs the last N seconds from the CaptureBuffer, resamples, dithers and writes
    a .wav file on a background thread. Lives in the processor, so an export
    keeps running even when the editor window is closed.
*/
class ClipExporter : private juce::Thread
{
public:
    enum class State { idle, working, done, failed };

    struct Request
    {
        int64_t endPosition = 0;   // absolute sample position in the CaptureBuffer
        int64_t numSamples = 0;
        double sourceRate = 0.0;
        double targetRate = 0.0;   // 0 = same as source
        int bitDepth = 24;
        int minutesRequested = 1;
    };

    /** A small min/max overview of the exported clip, for the preview in the UI. */
    struct Overview
    {
        std::vector<float> mins, maxs;
    };

    ClipExporter (CaptureBuffer& source, std::mutex& sourceMutex);
    ~ClipExporter() override;

    /** Starts an export. Returns false if one is already running. Message thread. */
    bool start (const Request& request);

    State getState() const noexcept      { return state.load(); }
    float getProgress() const noexcept   { return progress.load(); }

    juce::File getLastFile() const;
    juce::String getLastError() const;
    double getLastLengthSeconds() const;
    Overview getLastOverview() const;

    static juce::File getExportFolder();

private:
    void run() override;
    bool exportClip (const Request& r, juce::String& error);

    CaptureBuffer& buffer;
    std::mutex& bufferMutex;

    Request pending;
    std::atomic<State> state { State::idle };
    std::atomic<float> progress { 0.0f };

    mutable juce::CriticalSection resultLock;
    juce::File lastFile;
    juce::String lastError;
    double lastLengthSeconds = 0.0;
    Overview lastOverview;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ClipExporter)
};

} // namespace mmr
