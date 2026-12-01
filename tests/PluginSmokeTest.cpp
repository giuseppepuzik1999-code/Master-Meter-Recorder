// End-to-end smoke test: feed audio through the processor, check pass-through and
// latency, grab the last minute, and check the exported .wav. Optionally renders
// the editor to a PNG (pass a path as the first argument; needs a display).

#include "PluginProcessor.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdio>

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

static int failures = 0;
#define CHECK(cond) do { if (! (cond)) { std::printf ("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (false)

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;

    std::unique_ptr<MasterMeterRecorderProcessor> p (dynamic_cast<MasterMeterRecorderProcessor*> (createPluginFilter()));
    CHECK (p != nullptr);

    const double rate = 48000.0;
    const int block = 512;
    p->setPlayConfigDetails (2, 2, rate, block);
    p->prepareToPlay (rate, block);
    CHECK (p->getLatencySamples() == 0);

    juce::AudioBuffer<float> buffer (2, block);
    juce::MidiBuffer midi;
    bool passThrough = true;
    int64_t n = 0;

    // 75 seconds of a 440 Hz tone with a slow envelope
    const auto totalBlocks = (int) (75.0 * rate / block);

    for (int b = 0; b < totalBlocks; ++b)
    {
        for (int i = 0; i < block; ++i, ++n)
        {
            const auto t = (double) n / rate;
            const auto v = (float) (0.5 * std::sin (2.0 * juce::MathConstants<double>::pi * 440.0 * t)
                                    * (0.6 + 0.4 * std::sin (t * 0.7)));
            buffer.setSample (0, i, v);
            buffer.setSample (1, i, -v);
        }

        juce::AudioBuffer<float> copy (buffer);
        p->processBlock (buffer, midi);

        for (int c = 0; c < 2; ++c)
            passThrough &= std::memcmp (copy.getReadPointer (c), buffer.getReadPointer (c), sizeof (float) * block) == 0;
    }

    CHECK (passThrough);
    CHECK (std::abs (p->getRecordedSeconds() - 75.0) < 0.1);

    // Grab the last minute as 44.1 kHz / 16 bit
    p->targetRateIndex = 1;
    p->bitDepthIndex = 0;
    CHECK (p->grabLastMinutes (1));

    auto& exporter = p->getExporter();
    for (int i = 0; i < 600 && exporter.getState() == mmr::ClipExporter::State::working; ++i)
        juce::Thread::sleep (50);

    CHECK (exporter.getState() == mmr::ClipExporter::State::done);
    const auto file = exporter.getLastFile();
    std::printf ("exported: %s (%s)\n", file.getFullPathName().toRawUTF8(), exporter.getLastError().toRawUTF8());

    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (file.createInputStream().release(), true));
    CHECK (reader != nullptr);

    if (reader != nullptr)
    {
        std::printf ("wav: %.0f Hz, %d bit, %d ch, %lld samples\n", reader->sampleRate, (int) reader->bitsPerSample,
                     (int) reader->numChannels, (long long) reader->lengthInSamples);
        CHECK ((int) reader->sampleRate == 44100);
        CHECK (reader->bitsPerSample == 16);
        CHECK (reader->numChannels == 2);
        CHECK (reader->lengthInSamples == 44100 * 60);

        // The file starts exactly 60 s before the last sample we fed.
        const auto clipStart = (double) n / rate - 60.0;
        juce::AudioBuffer<float> tail (2, 4410);
        reader->read (&tail, 0, 4410, reader->lengthInSamples - 4410, true, true);
        float maxDiff = 0.0f;
        for (int i = 100; i < 4310; ++i)
        {
            const auto t = clipStart + (double) (reader->lengthInSamples - 4410 + i) / 44100.0;
            const auto expected = (float) (0.5 * std::sin (2.0 * juce::MathConstants<double>::pi * 440.0 * t)
                                           * (0.6 + 0.4 * std::sin (t * 0.7)));
            maxDiff = juce::jmax (maxDiff, std::abs (tail.getSample (0, i) - expected), std::abs (tail.getSample (1, i) + expected));
        }
        std::printf ("max deviation from source signal: %.6f\n", maxDiff);
        CHECK (maxDiff < 0.002f);
    }

    file.deleteFile();

    if (argc > 1)
    {
        p->targetRateIndex = 2;
        p->bitDepthIndex = 1;
        p->grabLastMinutes (1);
        while (exporter.getState() == mmr::ClipExporter::State::working)
            juce::Thread::sleep (50);

        std::unique_ptr<juce::AudioProcessorEditor> editor (p->createEditor());
        editor->setSize (560, 250);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (200);
        auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f);
        juce::File out { juce::String (argv[1]) };
        out.deleteFile();
        juce::FileOutputStream stream (out);
        juce::PNGImageFormat().writeImageToStream (image, stream);
        exporter.getLastFile().deleteFile();
        editor.reset();
    }

    std::printf (failures == 0 ? "Smoke test passed\n" : "Smoke test FAILED\n");
    return failures == 0 ? 0 : 1;
}
