#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "PluginProcessor.h"
#include "gui/Controls.h"
#include "gui/LookAndFeel.h"
#include "gui/Views.h"

namespace slitage::ui
{
/** Everything in the window, laid out at one fixed logical size. The editor scales it to the window,
    so the whole interface (text included) grows on a large screen or a projector. */
class MainView : public juce::Component
{
public:
    static constexpr int logicalWidth = 1180, logicalHeight = 760;

    MainView (SlitageAudioProcessor&, juce::LookAndFeel&);
    ~MainView() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    /** Pulls new analysis data and moves the displays one step. */
    void tick (float dt);

private:
    /** The parts of the window that do not move (the foil, the plates and their bands), drawn once into
        an image: drawBackdrop() shows it, paintBackdrop() draws it. */
    void drawBackdrop (juce::Graphics&);
    void paintBackdrop (juce::Graphics&);

    void showPresetMenu();
    void showMainMenu();
    void beginSavePreset();
    void finishSavePreset (bool save);
    void openManual();
    void showCalibrationMenu();
    void updateHeader();
    void updateSections();
    void setAutoBandwidth (bool shouldBeAuto);

    SlitageAudioProcessor& proc;
    juce::LookAndFeel& lnf;

    // Header
    juce::TextButton presetButton, saveButton { "SAVE" }, abA { "A" }, abB { "B" }, abCopy { "A > B" }, bypassButton { "BYPASS" };
    IconButton prevPreset { "Previous preset", IconButton::Icon::Previous },
               nextPreset { "Next preset", IconButton::Icon::Next },
               undoButton { "Undo", IconButton::Icon::Undo },
               redoButton { "Redo", IconButton::Icon::Redo },
               menuButton { "Menu", IconButton::Icon::Menu };
    juce::TextEditor presetNameEditor;

    // Tube
    PowerButton tubePower;
    GroupedChoice tubeType;   // preamp | power
    Knob tubeDrive, tubeBias;
    VuMeterView tubeMeter;

    // Tape
    PowerButton tapePower;
    GroupedChoice tapeSpeed;   // cassette | reel to reel
    Knob tapeDrive, tapeBias, tapeWow, tapeFlutter, tapeNoise;
    ScopeView tapeScope;

    // Codec
    PowerButton codecPower;
    SegmentedChoice blockChoice, lossMode, listen;
    Knob bitrate, bandwidth, packetLoss, jitter;
    juce::TextButton jointButton { "JOINT STEREO" }, autoButton { "AUTO" };
    GoniometerView goniometer;

    // Global
    ChainView chainView;
    Knob emphLow, emphLowFreq, emphHigh, emphHighFreq;   // around the tube and the tape
    Knob input, output, mix;
    LevelMeters meters;
    MenuLabel calibrationLabel;   // 0 VU = -18 dBFS
    juce::TextButton lowLatencyButton { "LOW LATENCY" };

    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> bypassAttachment, jointAttachment;
    juce::ParameterAttachment autoAttachment;

    // Layout
    CachedLayer backdrop { 0.5f };
    juce::Rectangle<int> headerArea, globalCard, chainLabel, emphasisLabel, levelLabel, latencyArea;
    std::array<juce::Rectangle<int>, 3> cards, bands;   // by section (tube, tape, codec), placed in chain order
    std::array<juce::Rectangle<int>, 4> rowLabels;   // TYPE, SPEED, BLOCK, LISTEN

    // What is shown
    juce::String shownPresetText, shownPresetTip, shownLatency;
    std::array<bool, 3> sectionOn { { true, true, true } };
    bool shownLowLatency = false, shownPowerTube = false;
    double shownCalibration = 0.0;
    int shownChain = 0;
    juce::String shownAutoBandwidth;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainView)
};
} // namespace slitage::ui

//==============================================================================
class SlitageAudioProcessorEditor : public juce::AudioProcessorEditor,
                                    private juce::Timer
{
public:
    explicit SlitageAudioProcessorEditor (SlitageAudioProcessor&);
    ~SlitageAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;

    /** Pulls analysis data and settles the displays immediately (used for screenshots in tests). */
    void settleForSnapshot (int frames = 90);

private:
    void timerCallback() override;
    void tick (float dt);

    SlitageAudioProcessor& proc;
    slitage::ui::SlitageLookAndFeel lnf;
    slitage::ui::MainView view;
    juce::TooltipWindow tooltips { this, 650 };
    double lastTickTime = 0.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SlitageAudioProcessorEditor)
};
