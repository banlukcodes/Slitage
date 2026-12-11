#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "Parameters.h"
#include "Presets.h"
#include "UndoHistory.h"
#include "dsp/Engine.h"
#include "update/UpdateService.h"

class SlitageAudioProcessor : public juce::AudioProcessor
{
public:
    SlitageAudioProcessor();
    ~SlitageAudioProcessor() override = default;

    //==============================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;
    using AudioProcessor::processBlockBypassed;

    //==============================================================================
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override                         { return true; }

    const juce::String getName() const override             { return "Slitage"; }
    bool acceptsMidi() const override                       { return false; }
    bool producesMidi() const override                      { return false; }
    bool isMidiEffect() const override                      { return false; }
    double getTailLengthSeconds() const override            { return 0.2; }

    int getNumPrograms() override                           { return 1; }
    int getCurrentProgram() override                        { return 0; }
    void setCurrentProgram (int) override                   {}
    const juce::String getProgramName (int) override        { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorParameter* getBypassParameter() const override;

    //==============================================================================
    slitage::dsp::Engine& getEngine() noexcept              { return engine; }

    /** The latency reported to the host, in milliseconds. */
    double getCurrentLatencyMs() const noexcept;

    /** Low latency, for recording and monitoring through the cassette: the codec is taken out of the
        chain and the cassette's wow/flutter delay is shortened (see dsp::EngineParams). It changes the
        latency, so it is not a parameter: it is set from the window and stored with the session, not
        with presets, A/B or undo. Message thread. */
    void setLowLatency (bool);
    bool isLowLatency() const noexcept                      { return lowLatency.load (std::memory_order_relaxed); }

    /** Calibration: the level in dBFS that the cassette treats as its reference level, 0 dB = 200 nWb/m
        on the tape (see dsp::EngineParams). A studio setting like the latency mode: stored with the
        session, not with presets, A/B or undo. A new instance starts at the default kept in the user's
        settings file (-18 dBFS if there is none); a session saved before calibration existed opens at
        -18 dBFS. Message thread. */
    void setCalibration (double dbfs);
    double getCalibration() const noexcept                  { return calibration.load (std::memory_order_relaxed); }

    /** The calibrations offered, in dBFS (the nearest one is used). */
    static const std::vector<double>& calibrationChoices();
    static double nearestCalibration (double dbfs);

    /** The default calibration for new instances, kept in a small settings file of the user's. Until a default is
        saved there, one saved by 2.0.0 in the folder of the maker's old name (Lindra Audio) is used. */
    static juce::File getSettingsFile();
    static juce::File getOldSettingsFile();
    static double getDefaultCalibration();
    static bool setDefaultCalibration (double dbfs);

    /** Hosts keep their own presets for a plug-in (.aupreset, .vstpreset) in ~/Library/Audio/Presets/<maker>/<plug-in>.
        Moves the ones saved while the maker was called Lindra Audio (before 2.0.1) to the folder of its new name,
        Kompass. A preset whose name is already taken there stays where it was. */
    static void moveHostPresetsToNewMakerName (const juce::File& presetsFolder);

    double getCurrentSampleRate() const noexcept            { return preparedSampleRate; }
    int getNumProcessedChannels() const noexcept            { return preparedChannels; }

    juce::AudioProcessorValueTreeState apvts;
    slitage::PresetManager presets { apvts };
    slitage::UndoHistory undoHistory { *this };

    // GUI settings stored with the session
    int editorWidth = 1180, editorHeight = 760;

    /** New versions (the Update button): shared by every Slitage in the host, and silent until a window
        asks (see update/UpdateService.h). */
    juce::SharedResourcePointer<slitage::update::Service> updates;

private:
    void process (juce::AudioBuffer<float>&, bool forceBypass);

    slitage::dsp::Engine engine;
    slitage::params::Pointers p;
    juce::AudioParameterBool* bypassParam = nullptr;

    double preparedSampleRate = 0.0;
    int preparedChannels = 2;
    bool prepared = false;

    std::atomic<bool> lowLatency { false };
    std::atomic<double> calibration { slitage::dsp::alignmentRmsDbfs };
    std::array<std::atomic<int>, 2> latencyByMode {};   // [normal, low], set in prepareToPlay

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SlitageAudioProcessor)
};
