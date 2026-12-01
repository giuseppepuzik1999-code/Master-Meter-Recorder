#include "ClipExporter.h"

#include "core/Resampler.h"

#include <thread>

namespace mmr
{

ClipExporter::ClipExporter (CaptureBuffer& source, std::mutex& sourceMutex)
    : juce::Thread ("MMR Clip Export"), buffer (source), bufferMutex (sourceMutex)
{
}

ClipExporter::~ClipExporter()
{
    stopThread (10000);
}

bool ClipExporter::start (const Request& request)
{
    if (state.load() == State::working)
        return false;

    stopThread (2000); // the previous run has already finished, this just joins it

    pending = request;
    progress.store (0.0f);
    state.store (State::working);
    startThread (juce::Thread::Priority::low);
    return true;
}

juce::File ClipExporter::getLastFile() const
{
    const juce::ScopedLock sl (resultLock);
    return lastFile;
}

juce::String ClipExporter::getLastError() const
{
    const juce::ScopedLock sl (resultLock);
    return lastError;
}

double ClipExporter::getLastLengthSeconds() const
{
    const juce::ScopedLock sl (resultLock);
    return lastLengthSeconds;
}

ClipExporter::Overview ClipExporter::getLastOverview() const
{
    const juce::ScopedLock sl (resultLock);
    return lastOverview;
}

juce::File ClipExporter::getExportFolder()
{
    return juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("Master Meter Recorder");
}

void ClipExporter::run()
{
    juce::String error;
    const auto ok = exportClip (pending, error);

    if (! ok)
    {
        const juce::ScopedLock sl (resultLock);
        lastError = error;
    }

    state.store (ok ? State::done : State::failed);
}

static juce::String rateLabel (double rate)
{
    const auto k = rate / 1000.0;
    auto s = juce::String (k, std::abs (k - std::round (k)) < 1.0e-6 ? 0 : 1);
    return s.replaceCharacter ('.', 'k') + (s.containsChar ('.') ? "" : "k");
}

bool ClipExporter::exportClip (const Request& r, juce::String& error)
{
    // 1) Copy the requested range out of the ring buffer.
    juce::AudioBuffer<float> clip;
    int64_t numSamples = 0;
    double sourceRate = r.sourceRate;

    {
        std::lock_guard<std::mutex> lock (bufferMutex);

        if (buffer.getCapacity() <= 0 || std::abs (buffer.getSampleRate() - r.sourceRate) > 1.0e-6)
        {
            error = "Puffer wurde neu initialisiert, bitte erneut versuchen.";
            return false;
        }

        const auto oldest = std::max<int64_t> (0, buffer.getTotalWritten() - buffer.getCapacity());
        const auto start = std::max (r.endPosition - r.numSamples, oldest);
        numSamples = r.endPosition - start;

        if (numSamples <= 0)
        {
            error = "Noch kein Audio im Puffer.";
            return false;
        }

        clip.setSize (buffer.getNumChannels(), (int) numSamples);
        const auto invalid = buffer.read (start, numSamples, clip.getArrayOfWritePointers());

        if (invalid > 0) // overwritten while copying: drop those samples
        {
            numSamples -= invalid;

            for (int c = 0; c < clip.getNumChannels(); ++c)
                std::memmove (clip.getWritePointer (c), clip.getReadPointer (c) + invalid, (size_t) numSamples * sizeof (float));

            clip.setSize (clip.getNumChannels(), (int) numSamples, true);
        }
    }

    progress.store (0.05f);

    // 2) Resample (each channel on its own thread).
    const auto targetRate = r.targetRate > 0.0 ? r.targetRate : sourceRate;
    const auto numChannels = clip.getNumChannels();

    if (std::abs (targetRate - sourceRate) > 0.5)
    {
        Resampler resampler (sourceRate, targetRate);
        std::vector<std::vector<float>> out ((size_t) numChannels);
        std::atomic<float> channelProgress[CaptureBuffer::maxChannels] {};
        std::atomic<bool> cancelled { false };

        auto work = [&] (int c)
        {
            const auto ok = resampler.process (clip.getReadPointer (c), numSamples, out[(size_t) c],
                                               [&] (double p)
                                               {
                                                   channelProgress[c].store ((float) p);

                                                   if (c == 0)
                                                   {
                                                       float sum = 0.0f;
                                                       for (int i = 0; i < numChannels; ++i)
                                                           sum += channelProgress[i].load();
                                                       progress.store (0.05f + 0.85f * sum / (float) numChannels);
                                                   }

                                                   return ! threadShouldExit() && ! cancelled.load();
                                               });
            if (! ok)
                cancelled.store (true);
        };

        std::vector<std::thread> helpers;
        for (int c = 1; c < numChannels; ++c)
            helpers.emplace_back (work, c);

        work (0);

        for (auto& t : helpers)
            t.join();

        if (cancelled.load())
        {
            error = "Abgebrochen.";
            return false;
        }

        numSamples = (int64_t) out[0].size();
        clip.setSize (numChannels, (int) numSamples, false, false, false);

        for (int c = 0; c < numChannels; ++c)
            std::copy (out[(size_t) c].begin(), out[(size_t) c].end(), clip.getWritePointer (c));
    }

    progress.store (0.9f);

    // 3) Dither when reducing to 16 bit.
    if (r.bitDepth == 16)
        for (int c = 0; c < numChannels; ++c)
            TpdfDither (16, 0x9e3779b9u + (uint32_t) c).apply (clip.getWritePointer (c), numSamples);

    // 4) Write the .wav file.
    auto folder = getExportFolder();

    if (! folder.isDirectory() && ! folder.createDirectory())
    {
        error = "Ordner konnte nicht angelegt werden: " + folder.getFullPathName();
        return false;
    }

    const auto seconds = (double) numSamples / targetRate;
    const auto name = "MMR_" + juce::Time::getCurrentTime().formatted ("%Y-%m-%d_%H-%M-%S")
                    + "_" + juce::String (r.minutesRequested) + "min_"
                    + rateLabel (targetRate) + "_" + juce::String (r.bitDepth) + (r.bitDepth == 32 ? "f" : "bit");
    auto file = folder.getNonexistentChildFile (name, ".wav", false);

    {
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);

        if (! static_cast<juce::FileOutputStream*> (stream.get())->openedOk())
        {
            error = "Datei konnte nicht geschrieben werden: " + file.getFullPathName();
            return false;
        }

        juce::WavAudioFormat wav;
        const auto options = juce::AudioFormatWriterOptions {}
                                 .withSampleRate (targetRate)
                                 .withNumChannels (numChannels)
                                 .withBitsPerSample (r.bitDepth)
                                 .withSampleFormat (r.bitDepth == 32 ? juce::AudioFormatWriterOptions::SampleFormat::floatingPoint
                                                                     : juce::AudioFormatWriterOptions::SampleFormat::integral);
        auto writer = wav.createWriterFor (stream, options);

        if (writer == nullptr)
        {
            error = "WAV-Writer konnte nicht erstellt werden.";
            file.deleteFile();
            return false;
        }

        constexpr int chunk = 65536;

        for (int64_t pos = 0; pos < numSamples; pos += chunk)
        {
            const auto n = (int) std::min<int64_t> (chunk, numSamples - pos);

            if (! writer->writeFromAudioSampleBuffer (clip, (int) pos, n))
            {
                error = "Schreibfehler.";
                writer.reset();
                file.deleteFile();
                return false;
            }

            progress.store (0.9f + 0.1f * (float) (pos + n) / (float) numSamples);
        }
    }

    // 5) Overview for the drag tile.
    Overview overview;
    constexpr int points = 400;
    overview.mins.assign (points, 0.0f);
    overview.maxs.assign (points, 0.0f);

    for (int p = 0; p < points; ++p)
    {
        const auto a = (int64_t) p * numSamples / points;
        const auto b = std::max (a + 1, (int64_t) (p + 1) * numSamples / points);
        float lo = 0.0f, hi = 0.0f;

        for (int c = 0; c < numChannels; ++c)
        {
            const auto* d = clip.getReadPointer (c);
            for (auto i = a; i < std::min (b, numSamples); ++i)
            {
                lo = std::min (lo, d[i]);
                hi = std::max (hi, d[i]);
            }
        }

        overview.mins[(size_t) p] = lo;
        overview.maxs[(size_t) p] = hi;
    }

    {
        const juce::ScopedLock sl (resultLock);
        lastFile = file;
        lastError = {};
        lastLengthSeconds = seconds;
        lastOverview = std::move (overview);
    }

    progress.store (1.0f);
    return true;
}

} // namespace mmr
