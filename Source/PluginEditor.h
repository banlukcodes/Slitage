#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "PluginProcessor.h"
#include "gui/Controls.h"
#include "gui/LookAndFeel.h"
#include "gui/Views.h"

#include <optional>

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

    /** Shows the Update button as if the update service reported this (screenshots and tests). */
    void showUpdateForSnapshot (const update::Service::Status&);

    /** Where the name "Slitage" stands in the header bar: the Update button keeps clear of it. */
    static juce::Rectangle<float> wordmarkBounds();

private:
    /** The parts of the window that do not move (the sky, the header bar, the panes of glass, the bands
        and the wells of the displays), drawn once into an image. */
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

    // The Update button (see update/UpdateService.h)
    update::Service::Status currentUpdateStatus() const;
    void updateUpdateButton();
    void updateButtonClicked();
    void checkForUpdatesNow();
    void confirmInstall (const update::Release&);
    void startInstall();
    void showRestartMessage (const update::Release&);
    void showInstallFailed (const juce::String& error);
    void showMessage (const juce::String& title, const juce::String& message);

    SlitageAudioProcessor& proc;
    juce::LookAndFeel& lnf;

    // Header
    PresetField presetButton;
    juce::TextButton saveButton { "Save" }, abA { "A" }, abB { "B" }, abCopy, bypassButton { "Bypass" };
    IconButton prevPreset { "Previous preset", IconButton::Icon::Previous },
               nextPreset { "Next preset", IconButton::Icon::Next },
               undoButton { "Undo", IconButton::Icon::Undo },
               redoButton { "Redo", IconButton::Icon::Redo },
               menuButton { "Menu", IconButton::Icon::Menu };
    juce::TextEditor presetNameEditor;
    juce::TextButton updateButton;   // a green pill after the name, only while there is a new version

    // Cassette
    PowerButton tapePower;
    SegmentedChoice tapeType, tapeDeck;
    Knob tapeDrive, tapeBias, tapeWow, tapeFlutter, tapeWear, tapeAzimuth, tapeNoise, tapeGeneration;
    CassetteView cassette;

    // Codec
    PowerButton codecPower;
    SegmentedChoice blockChoice, lossMode, listen;
    Knob bitrate, bandwidth, packetLoss, jitter;
    juce::TextButton jointButton { "Joint stereo" }, autoButton { "Auto" };
    SpectrumView spectrum;

    // Global
    ChainView chainView;
    Knob emphLow, emphLowFreq, emphHigh, emphHighFreq;   // around the cassette
    Knob input, output, mix;
    LevelMeters meters;
    MenuLabel calibrationLabel;   // 0 VU = -18 dBFS
    juce::TextButton lowLatencyButton { "Low latency" };

    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> bypassAttachment, jointAttachment;
    juce::ParameterAttachment autoAttachment;

    CachedLayer backdrop { 0.5f };
    juce::Rectangle<int> latencyArea;

    // What is shown
    juce::String shownPresetText, shownPresetTip, shownLatency;
    std::array<bool, 2> sectionOn { { true, true } };   // cassette, codec
    bool shownLowLatency = false;
    double shownCalibration = 0.0;
    juce::String shownAutoBandwidth;

    // The Update button
    std::optional<update::Service::Status> updateOverride;   // set by showUpdateForSnapshot()
    juce::String shownUpdateText;
    bool awaitingCheck = false, awaitingInstall = false;     // answers to what was started in this window
    int checksBefore = 0, installsBefore = 0;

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

    /** Shows the Update button as if the update service reported this (screenshots and tests). */
    void showUpdateForSnapshot (const slitage::update::Service::Status& status)   { view.showUpdateForSnapshot (status); }

private:
    void timerCallback() override;
    void tick (float dt);

    SlitageAudioProcessor& proc;
    slitage::ui::SlitageLookAndFeel lnf;
    slitage::ui::MainView view;
    juce::TooltipWindow tooltips { this, 650 };
    double lastTickTime = 0.0, openedAt = 0.0;
    bool knownUpdateShown = false, updateCheckStarted = false;   // see timerCallback()

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SlitageAudioProcessorEditor)
};
