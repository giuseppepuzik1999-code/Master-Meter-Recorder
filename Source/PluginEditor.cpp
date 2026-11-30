#include "PluginEditor.h"

namespace mmr::ui
{

static juce::String formatTime (double seconds)
{
    const auto total = (int) std::floor (seconds);
    return juce::String (total / 60) + ":" + juce::String (total % 60).paddedLeft ('0', 2);
}

//==============================================================================
juce::String WaveformView::spanName (int index)
{
    const auto s = spans[juce::jlimit (0, (int) std::size (spans) - 1, index)];
    return s < 60.0 ? juce::String ((int) s) + " s" : juce::String ((int) (s / 60.0)) + " min";
}

void WaveformView::changeSpan (int delta)
{
    const auto count = (int) std::size (spans);
    processor.viewSpanIndex = (processor.viewSpanIndex.load() + delta + count) % count;

    if (onSpanChanged)
        onSpanChanged();

    repaint();
}

void WaveformView::mouseUp (const juce::MouseEvent& e)
{
    if (e.mouseWasClicked())
        changeSpan (e.mods.isRightButtonDown() ? -1 : 1);
}

void WaveformView::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
{
    if (std::abs (wheel.deltaY) > 1.0e-6f)
        changeSpan (wheel.deltaY > 0.0f ? -1 : 1);
}

void WaveformView::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    const auto width = getWidth();
    const auto midY = bounds.getCentreY();
    const auto halfHeight = bounds.getHeight() * 0.5f - 2.0f;

    g.setColour (Colours::panel);
    g.fillRoundedRectangle (bounds, 4.0f);

    // Grid: centre line and -6 dB lines
    g.setColour (Colours::grid);
    g.drawHorizontalLine ((int) midY, 0.0f, bounds.getRight());
    g.drawHorizontalLine ((int) (midY - halfHeight * 0.5f), 0.0f, bounds.getRight());
    g.drawHorizontalLine ((int) (midY + halfHeight * 0.5f), 0.0f, bounds.getRight());

    const auto span = spans[juce::jlimit (0, (int) std::size (spans) - 1, processor.viewSpanIndex.load())];

    // Read the bins. The lock only guards against reallocation in prepareToPlay;
    // the audio thread never takes it. If it is busy, the last frame is redrawn.
    {
        std::unique_lock<std::mutex> lock (processor.getBufferMutex(), std::try_to_lock);

        if (lock.owns_lock())
        {
            const auto& history = processor.getPeakHistory();
            const auto binDuration = history.getBinDuration();
            columns.assign ((size_t) juce::jmax (width, 0), {});

            if (binDuration > 0.0 && width > 0)
            {
                const auto binsPerPixel = span / binDuration / width;
                const auto latest = history.getNumWritten();
                // Columns are aligned to absolute bin positions, so the picture scrolls without jitter.
                const auto lastColumn = (int64_t) std::floor ((double) latest / binsPerPixel) - 1;

                for (int x = 0; x < width; ++x)
                {
                    const auto column = lastColumn - (width - 1 - x);
                    const auto first = (int64_t) std::floor ((double) column * binsPerPixel);
                    const auto last = juce::jmax (first + 1, (int64_t) std::floor ((double) (column + 1) * binsPerPixel));

                    mmr::PeakHistory::Bin agg { 0.0f, 0.0f, 0.0f };

                    for (auto i = first; i < last; ++i)
                    {
                        const auto bin = history.getBin (i);
                        agg.min = juce::jmin (agg.min, bin.min);
                        agg.max = juce::jmax (agg.max, bin.max);
                        agg.rms = juce::jmax (agg.rms, bin.rms);
                    }

                    columns[(size_t) x] = agg;
                }
            }
        }
    }

    for (int x = 0; x < (int) columns.size(); ++x)
    {
        const auto& c = columns[(size_t) x];
        const auto top = midY - juce::jlimit (0.0f, 1.0f, c.max) * halfHeight;
        const auto bottom = midY - juce::jlimit (-1.0f, 0.0f, c.min) * halfHeight;

        g.setColour (c.max >= 0.999f || c.min <= -0.999f ? Colours::record : Colours::waveDim);
        g.fillRect ((float) x, top, 1.0f, juce::jmax (1.0f, bottom - top));

        const auto r = juce::jlimit (0.0f, 1.0f, c.rms) * halfHeight;
        g.setColour (Colours::wave);
        g.fillRect ((float) x, midY - r, 1.0f, juce::jmax (1.0f, 2.0f * r));
    }

    g.setColour (Colours::textDim);
    g.setFont (juce::FontOptions (11.0f));
    g.drawText ("-" + spanName (processor.viewSpanIndex.load()), getLocalBounds().reduced (6, 3), juce::Justification::topLeft);
    g.drawText ("jetzt", getLocalBounds().reduced (6, 3), juce::Justification::topRight);

    g.setColour (Colours::outline);
    g.drawRoundedRectangle (bounds.reduced (0.5f), 4.0f, 1.0f);
}

//==============================================================================
void LevelMeter::setLevels (float left, float right)
{
    const float in[2] { left, right };

    for (int c = 0; c < 2; ++c)
    {
        level[c] = juce::jmax (in[c], level[c] * 0.88f);

        if (in[c] >= hold[c])
        {
            hold[c] = in[c];
            holdFrames[c] = 60;
        }
        else if (--holdFrames[c] <= 0)
        {
            hold[c] *= 0.92f;
        }
    }

    repaint();
}

void LevelMeter::paint (juce::Graphics& g)
{
    const auto toY = [this] (float gain)
    {
        const auto db = juce::Decibels::gainToDecibels (gain, -60.0f);
        return juce::jmap (db, -60.0f, 0.0f, (float) getHeight(), 0.0f);
    };

    g.setColour (Colours::panel);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 3.0f);

    const auto barWidth = (getWidth() - 3) / 2;

    for (int c = 0; c < 2; ++c)
    {
        const auto x = 1 + c * (barWidth + 1);
        const auto y = toY (level[c]);

        juce::ColourGradient gradient (Colours::record, 0.0f, 0.0f, Colours::wave, 0.0f, (float) getHeight(), false);
        gradient.addColour (0.15, Colours::accent);
        g.setGradientFill (gradient);
        g.fillRect ((float) x, y, (float) barWidth, (float) getHeight() - y);

        g.setColour (hold[c] >= 1.0f ? Colours::record : Colours::text);
        g.fillRect ((float) x, toY (hold[c]), (float) barWidth, 1.5f);
    }

    g.setColour (Colours::outline);
    g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 3.0f, 1.0f);
}

//==============================================================================
void DragTile::update()
{
    const auto newState = exporter.getState();
    const auto newProgress = exporter.getProgress();

    if (newState != state || std::abs (newProgress - progress) > 0.002f)
    {
        if (newState == mmr::ClipExporter::State::done && state != newState)
        {
            file = exporter.getLastFile();
            seconds = exporter.getLastLengthSeconds();
            overview = exporter.getLastOverview();
            setTooltip (file.getFullPathName() + "\nIn die DAW ziehen. Doppelklick zeigt die Datei im Ordner.");
        }
        else if (newState == mmr::ClipExporter::State::failed)
        {
            setTooltip (exporter.getLastError());
        }

        state = newState;
        progress = newProgress;
        repaint();
    }
}

void DragTile::paint (juce::Graphics& g)
{
    using State = mmr::ClipExporter::State;
    const auto bounds = getLocalBounds().toFloat().reduced (0.5f);

    g.setColour (Colours::panel);
    g.fillRoundedRectangle (bounds, 4.0f);
    g.setFont (juce::FontOptions (12.0f));

    if (state == State::working)
    {
        auto bar = bounds.reduced (8.0f).withHeight (4.0f).withY (bounds.getBottom() - 12.0f);
        g.setColour (Colours::outline);
        g.fillRoundedRectangle (bar, 2.0f);
        g.setColour (Colours::accent);
        g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * progress), 2.0f);
        g.setColour (Colours::text);
        g.drawText ("Resample & Export ... " + juce::String (juce::roundToInt (progress * 100.0f)) + " %",
                    getLocalBounds().reduced (8, 4).withTrimmedBottom (12), juce::Justification::centred);
    }
    else if (state == State::done && ! overview.mins.empty())
    {
        const auto area = bounds.reduced (6.0f, 6.0f);
        const auto midY = area.getCentreY();
        const auto half = area.getHeight() * 0.5f;
        const auto n = (int) overview.mins.size();

        g.setColour (Colours::accent.withAlpha (0.55f));

        for (int x = 0; x < (int) area.getWidth(); ++x)
        {
            const auto i = juce::jlimit (0, n - 1, (int) ((float) x / area.getWidth() * (float) n));
            const auto top = midY - juce::jlimit (0.0f, 1.0f, overview.maxs[(size_t) i]) * half;
            const auto bottom = midY - juce::jlimit (-1.0f, 0.0f, overview.mins[(size_t) i]) * half;
            g.fillRect (area.getX() + (float) x, top, 1.0f, juce::jmax (1.0f, bottom - top));
        }

        auto label = getLocalBounds().reduced (8, 4);
        g.setColour (Colours::background.withAlpha (0.65f));
        g.fillRoundedRectangle (label.removeFromTop (18).toFloat().withWidth (juce::jmin ((float) label.getWidth(), 230.0f)), 3.0f);
        g.setColour (Colours::text);
        g.drawText (juce::String (juce::CharPointer_UTF8 ("\xe2\x87\xb1  In DAW ziehen  \xc2\xb7  ")) + formatTime (seconds),
                    getLocalBounds().reduced (12, 4).removeFromTop (18), juce::Justification::centredLeft);
    }
    else if (state == State::failed)
    {
        g.setColour (Colours::record);
        g.drawFittedText (exporter.getLastError(), getLocalBounds().reduced (8, 4), juce::Justification::centred, 2);
    }
    else
    {
        g.setColour (Colours::textDim);
        g.drawText (juce::String (juce::CharPointer_UTF8 ("Letzte 1 / 2 / 5 min holen \xe2\x86\x92 dann hier rausziehen")),
                    getLocalBounds().reduced (8, 4), juce::Justification::centred);
    }

    g.setColour (state == State::done ? Colours::accent : Colours::outline);
    g.drawRoundedRectangle (bounds, 4.0f, 1.0f);
}

void DragTile::mouseDown (const juce::MouseEvent& e)
{
    dragStarted = false;

    if (e.getNumberOfClicks() == 2 && file.existsAsFile())
        file.revealToUser();
}

void DragTile::mouseDrag (const juce::MouseEvent& e)
{
    if (dragStarted || state != mmr::ClipExporter::State::done || ! file.existsAsFile())
        return;

    if (e.getDistanceFromDragStart() < 4)
        return;

    dragStarted = true;
    juce::DragAndDropContainer::performExternalDragDropOfFiles ({ file.getFullPathName() }, false, this);
}

} // namespace mmr::ui

//==============================================================================
MasterMeterRecorderEditor::MasterMeterRecorderEditor (MasterMeterRecorderProcessor& p)
    : AudioProcessorEditor (&p), processor (p)
{
    using namespace mmr::ui;

    getLookAndFeel().setColour (juce::TextButton::buttonColourId, Colours::panel);
    getLookAndFeel().setColour (juce::TextButton::textColourOffId, Colours::text);
    getLookAndFeel().setColour (juce::ComboBox::backgroundColourId, Colours::panel);
    getLookAndFeel().setColour (juce::ComboBox::outlineColourId, Colours::outline);
    getLookAndFeel().setColour (juce::ComboBox::textColourId, Colours::text);
    getLookAndFeel().setColour (juce::ComboBox::arrowColourId, Colours::textDim);
    getLookAndFeel().setColour (juce::PopupMenu::backgroundColourId, Colours::panel);
    getLookAndFeel().setColour (juce::PopupMenu::textColourId, Colours::text);
    getLookAndFeel().setColour (juce::PopupMenu::highlightedBackgroundColourId, Colours::outline);
    getLookAndFeel().setColour (juce::TooltipWindow::backgroundColourId, Colours::panel);
    getLookAndFeel().setColour (juce::TooltipWindow::textColourId, Colours::text);

    addAndMakeVisible (waveform);
    addAndMakeVisible (meter);
    addAndMakeVisible (dragTile);

    waveform.onSpanChanged = [this] { updateSpanButton(); };

    for (int i = 0; i < 3; ++i)
    {
        const auto minutes = mmr::ExportFormat::clipMinutes[i];
        auto& b = grabButtons[i];
        b.setButtonText (juce::String (minutes) + " min");
        b.setTooltip ("Die letzten " + juce::String (minutes) + " Minuten als .wav exportieren");
        b.setColour (juce::TextButton::textColourOffId, Colours::accent);
        b.onClick = [this, minutes] { grab (minutes); };
        addAndMakeVisible (b);
    }

    for (int i = 0; i < (int) std::size (mmr::ExportFormat::targetRateNames); ++i)
        rateBox.addItem (mmr::ExportFormat::targetRateNames[i], i + 1);

    for (int i = 0; i < (int) std::size (mmr::ExportFormat::bitDepthNames); ++i)
        bitsBox.addItem (mmr::ExportFormat::bitDepthNames[i], i + 1);

    rateBox.setSelectedId (processor.targetRateIndex.load() + 1, juce::dontSendNotification);
    bitsBox.setSelectedId (processor.bitDepthIndex.load() + 1, juce::dontSendNotification);
    rateBox.setTooltip ("Ziel-Samplerate der exportierten Datei (Original = Projekt-Samplerate)");
    bitsBox.setTooltip ("Bit-Tiefe der exportierten Datei (16 bit mit TPDF-Dither)");
    rateBox.onChange = [this] { processor.targetRateIndex = rateBox.getSelectedId() - 1; };
    bitsBox.onChange = [this] { processor.bitDepthIndex = bitsBox.getSelectedId() - 1; };
    addAndMakeVisible (rateBox);
    addAndMakeVisible (bitsBox);

    spanButton.setTooltip ("Angezeigter Zeitraum (auch Klick oder Mausrad auf die Welle)");
    spanButton.onClick = [this]
    {
        processor.viewSpanIndex = (processor.viewSpanIndex.load() + 1) % (int) std::size (mmr::ui::WaveformView::spans);
        updateSpanButton();
    };
    addAndMakeVisible (spanButton);
    updateSpanButton();

    folderButton.setTooltip (juce::String (juce::CharPointer_UTF8 ("Export-Ordner \xc3\xb6" "ffnen")));
    folderButton.onClick = []
    {
        auto folder = mmr::ClipExporter::getExportFolder();
        folder.createDirectory();
        folder.startAsProcess();
    };
    addAndMakeVisible (folderButton);

    statusLabel.setFont (juce::FontOptions (12.0f));
    statusLabel.setColour (juce::Label::textColourId, Colours::textDim);
    statusLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (statusLabel);

    setResizable (true, true);
    setResizeLimits (440, 200, 1600, 800);
    setSize (processor.editorWidth.load(), processor.editorHeight.load());

    startTimerHz (60);
}

MasterMeterRecorderEditor::~MasterMeterRecorderEditor()
{
    stopTimer();
}

void MasterMeterRecorderEditor::updateSpanButton()
{
    spanButton.setButtonText (mmr::ui::WaveformView::spanName (processor.viewSpanIndex.load()));
    waveform.repaint();
}

void MasterMeterRecorderEditor::grab (int minutes)
{
    processor.grabLastMinutes (minutes);
    dragTile.update();
}

void MasterMeterRecorderEditor::paint (juce::Graphics& g)
{
    using namespace mmr::ui;
    g.fillAll (Colours::background);

    auto header = getLocalBounds().reduced (10, 0).removeFromTop (30);
    g.setColour (Colours::record);
    g.fillEllipse (header.removeFromLeft (10).withSizeKeepingCentre (8, 8).toFloat());
    header.removeFromLeft (6);
    g.setColour (Colours::text);
    g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
    g.drawText ("MASTER METER RECORDER", header, juce::Justification::centredLeft);
}

void MasterMeterRecorderEditor::resized()
{
    processor.editorWidth = getWidth();
    processor.editorHeight = getHeight();

    auto area = getLocalBounds().reduced (10, 0);

    auto header = area.removeFromTop (30);
    spanButton.setBounds (header.removeFromRight (58).reduced (0, 4));
    header.removeFromRight (8);
    statusLabel.setBounds (header.removeFromRight (juce::jmin (300, header.getWidth() - 190)));

    area.removeFromBottom (10);
    auto footer = area.removeFromBottom (62);
    area.removeFromBottom (8);

    meter.setBounds (area.removeFromRight (18));
    area.removeFromRight (6);
    waveform.setBounds (area);

    auto controls = footer.removeFromLeft (234);
    auto row1 = controls.removeFromTop (29);
    controls.removeFromTop (4);
    auto row2 = controls;

    const auto buttonWidth = (row1.getWidth() - 8) / 3;
    for (auto& b : grabButtons)
    {
        b.setBounds (row1.removeFromLeft (buttonWidth));
        row1.removeFromLeft (4);
    }

    rateBox.setBounds (row2.removeFromLeft (110));
    row2.removeFromLeft (4);
    bitsBox.setBounds (row2);

    footer.removeFromLeft (8);
    folderButton.setBounds (footer.removeFromRight (58).reduced (0, 16));
    footer.removeFromRight (6);
    dragTile.setBounds (footer);
}

void MasterMeterRecorderEditor::timerCallback()
{
    meter.setLevels (processor.takePeak (0), processor.takePeak (1));
    waveform.repaint();
    dragTile.update();

    const auto busy = processor.getExporter().getState() == mmr::ClipExporter::State::working;
    for (auto& b : grabButtons)
        b.setEnabled (! busy);

    const auto seconds = processor.getRecordedSeconds();
    const auto text = juce::String (juce::CharPointer_UTF8 ("\xe2\x97\x8f h\xc3\xb6rt zu  \xc2\xb7  Puffer "))
                    + mmr::ui::formatTime (seconds) + " / " + mmr::ui::formatTime (MasterMeterRecorderProcessor::maxClipSeconds);

    if (statusLabel.getText() != text)
        statusLabel.setText (text, juce::dontSendNotification);
}
