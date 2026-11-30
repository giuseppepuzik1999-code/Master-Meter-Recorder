#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "PluginProcessor.h"

namespace mmr::ui
{

namespace Colours
{
    const juce::Colour background { 0xff111317 };
    const juce::Colour panel      { 0xff191c22 };
    const juce::Colour outline    { 0xff2a2f38 };
    const juce::Colour grid       { 0xff232831 };
    const juce::Colour text       { 0xffd5d9e0 };
    const juce::Colour textDim    { 0xff7d8592 };
    const juce::Colour wave       { 0xff4fd1c5 };
    const juce::Colour waveDim    { 0xff2a7f78 };
    const juce::Colour accent     { 0xffffb547 };
    const juce::Colour record     { 0xffff4d5e };
}

/** Scrolling waveform of the master signal, drawn from the PeakHistory. */
class WaveformView final : public juce::Component
{
public:
    explicit WaveformView (MasterMeterRecorderProcessor& p) : processor (p) {}

    static constexpr double spans[] = { 10.0, 30.0, 60.0, 120.0, 300.0 };
    static juce::String spanName (int index);

    void paint (juce::Graphics& g) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) override;

    std::function<void()> onSpanChanged;

private:
    void changeSpan (int delta);

    MasterMeterRecorderProcessor& processor;
    std::vector<mmr::PeakHistory::Bin> columns;
};

/** Stereo peak meter with hold. */
class LevelMeter final : public juce::Component
{
public:
    void setLevels (float left, float right);
    void paint (juce::Graphics& g) override;

private:
    float level[2] {}, hold[2] {};
    int holdFrames[2] {};
};

/** Shows the export progress and, when done, the clip you can drag into the DAW. */
class DragTile final : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit DragTile (mmr::ClipExporter& e) : exporter (e) {}

    void update();
    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;

private:
    mmr::ClipExporter& exporter;
    mmr::ClipExporter::State state = mmr::ClipExporter::State::idle;
    float progress = 0.0f;
    juce::File file;
    double seconds = 0.0;
    mmr::ClipExporter::Overview overview;
    bool dragStarted = false;
};

} // namespace mmr::ui

class MasterMeterRecorderEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit MasterMeterRecorderEditor (MasterMeterRecorderProcessor&);
    ~MasterMeterRecorderEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void grab (int minutes);
    void updateSpanButton();

    MasterMeterRecorderProcessor& processor;

    mmr::ui::WaveformView waveform { processor };
    mmr::ui::LevelMeter meter;
    mmr::ui::DragTile dragTile { processor.getExporter() };

    juce::TextButton grabButtons[3];
    juce::TextButton spanButton, folderButton { "Ordner" };
    juce::ComboBox rateBox, bitsBox;
    juce::Label statusLabel;
    juce::TooltipWindow tooltips { this, 600 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MasterMeterRecorderEditor)
};
