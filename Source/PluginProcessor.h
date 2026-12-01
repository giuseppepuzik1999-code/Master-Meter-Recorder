#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <mutex>

#include "ClipExporter.h"
#include "core/CaptureBuffer.h"
#include "core/PeakHistory.h"

/**
    Master Meter Recorder

    Sits on the master bus, passes audio through untouched (zero latency) and
    keeps the last five minutes in a lock-free ring buffer.
*/
class MasterMeterRecorderProcessor final : public juce::AudioProcessor
{
public:
    static constexpr double maxClipSeconds = 5.0 * 60.0;
    static constexpr double safetySeconds = 15.0;   // slack so a 5 min grab is never overwritten while copying
    static constexpr double binSeconds = 0.005;     // waveform display resolution

    MasterMeterRecorderProcessor();
    ~MasterMeterRecorderProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    //==============================================================================
    // Used by the editor (message thread)

    /** Starts exporting the last N minutes with the current format settings. */
    bool grabLastMinutes (int minutes);

    double getRecordedSeconds() const noexcept;

    /** Returns and resets the peak level per channel since the last call. */
    float takePeak (int channel) noexcept { return peaks[channel & 1].exchange (0.0f); }

    const mmr::PeakHistory& getPeakHistory() const noexcept { return history; }
    std::mutex& getBufferMutex() noexcept { return bufferMutex; }
    mmr::ClipExporter& getExporter() noexcept { return exporter; }

    // UI settings, stored in the plugin state
    std::atomic<int> targetRateIndex { 0 };  // index into ExportFormat::targetRates
    std::atomic<int> bitDepthIndex { 1 };    // index into ExportFormat::bitDepths (24 bit)
    std::atomic<int> viewSpanIndex { 0 };    // index into the editor's display spans
    std::atomic<int> editorWidth { 560 }, editorHeight { 250 };

private:
    std::mutex bufferMutex; // guards reallocation only; never taken on the audio thread
    mmr::CaptureBuffer capture;
    mmr::PeakHistory history;
    mmr::ClipExporter exporter { capture, bufferMutex };
    std::atomic<float> peaks[2] {};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MasterMeterRecorderProcessor)
};
