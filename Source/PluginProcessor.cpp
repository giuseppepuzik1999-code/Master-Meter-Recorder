#include "PluginProcessor.h"
#include "PluginEditor.h"

MasterMeterRecorderProcessor::MasterMeterRecorderProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    setLatencySamples (0);
}

MasterMeterRecorderProcessor::~MasterMeterRecorderProcessor() = default;

void MasterMeterRecorderProcessor::prepareToPlay (double sampleRate, int)
{
    // Allocation happens here, never in processBlock. If the rate and channel
    // count did not change, the recorded history is kept.
    std::lock_guard<std::mutex> lock (bufferMutex);
    const auto channels = juce::jlimit (1, 2, getTotalNumInputChannels());
    capture.prepare (sampleRate, channels, maxClipSeconds + safetySeconds);
    history.prepare (sampleRate, binSeconds, maxClipSeconds + safetySeconds);
    setLatencySamples (0);
}

void MasterMeterRecorderProcessor::releaseResources()
{
    // Keep the buffer: the history should survive transport stops and re-prepares.
}

bool MasterMeterRecorderProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();

    if (in != out)
        return false;

    return in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo();
}

void MasterMeterRecorderProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    // The audio is passed through untouched: no copy, no delay, zero latency.
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = juce::jmin (2, getTotalNumInputChannels(), buffer.getNumChannels());

    if (numChannels <= 0 || numSamples <= 0)
        return;

    const auto* const* channels = buffer.getArrayOfReadPointers();

    capture.push (channels, numChannels, numSamples);
    history.push (channels, numChannels, numSamples);

    for (int c = 0; c < numChannels; ++c)
    {
        const auto level = buffer.getMagnitude (c, 0, numSamples);
        auto current = peaks[c].load (std::memory_order_relaxed);

        while (level > current && ! peaks[c].compare_exchange_weak (current, level, std::memory_order_relaxed))
        {
        }

        if (numChannels == 1) // mono: show the same level on both meters
            peaks[1].store (peaks[0].load (std::memory_order_relaxed), std::memory_order_relaxed);
    }
}

bool MasterMeterRecorderProcessor::grabLastMinutes (int minutes)
{
    mmr::ClipExporter::Request request;

    {
        std::lock_guard<std::mutex> lock (bufferMutex);
        request.sourceRate = capture.getSampleRate();
        request.endPosition = capture.getTotalWritten();
    }

    if (request.sourceRate <= 0.0 || request.endPosition <= 0)
        return false;

    const auto rateIndex = juce::jlimit (0, (int) std::size (mmr::ExportFormat::targetRates) - 1, targetRateIndex.load());
    const auto bitsIndex = juce::jlimit (0, (int) std::size (mmr::ExportFormat::bitDepths) - 1, bitDepthIndex.load());

    request.numSamples = (int64_t) std::llround (minutes * 60.0 * request.sourceRate);
    request.targetRate = mmr::ExportFormat::targetRates[rateIndex];
    request.bitDepth = mmr::ExportFormat::bitDepths[bitsIndex];
    request.minutesRequested = minutes;

    return exporter.start (request);
}

double MasterMeterRecorderProcessor::getRecordedSeconds() const noexcept
{
    const auto rate = capture.getSampleRate();
    return rate > 0.0 ? juce::jmin ((double) capture.getTotalWritten() / rate, maxClipSeconds) : 0.0;
}

void MasterMeterRecorderProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    juce::ValueTree state ("MasterMeterRecorder");
    state.setProperty ("targetRate", targetRateIndex.load(), nullptr);
    state.setProperty ("bitDepth", bitDepthIndex.load(), nullptr);
    state.setProperty ("viewSpan", viewSpanIndex.load(), nullptr);
    state.setProperty ("width", editorWidth.load(), nullptr);
    state.setProperty ("height", editorHeight.load(), nullptr);

    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void MasterMeterRecorderProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
    {
        const auto state = juce::ValueTree::fromXml (*xml);

        if (state.hasType ("MasterMeterRecorder"))
        {
            targetRateIndex = (int) state.getProperty ("targetRate", targetRateIndex.load());
            bitDepthIndex = (int) state.getProperty ("bitDepth", bitDepthIndex.load());
            viewSpanIndex = (int) state.getProperty ("viewSpan", viewSpanIndex.load());
            editorWidth = (int) state.getProperty ("width", editorWidth.load());
            editorHeight = (int) state.getProperty ("height", editorHeight.load());
        }
    }
}

juce::AudioProcessorEditor* MasterMeterRecorderProcessor::createEditor()
{
    return new MasterMeterRecorderEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MasterMeterRecorderProcessor();
}
