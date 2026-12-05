#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "dsp/Engine.h"

namespace slitage::params
{
inline constexpr const char* versionString = SLITAGE_VERSION_STRING;   // from project() in CMakeLists.txt

// Global
inline constexpr const char* input   = "input";
inline constexpr const char* output  = "output";
inline constexpr const char* mix     = "mix";
inline constexpr const char* bypass  = "bypass";
inline constexpr const char* chain   = "chain";

// Emphasis around the cassette
inline constexpr const char* emphLow      = "emph_low";
inline constexpr const char* emphLowFreq  = "emph_low_freq";
inline constexpr const char* emphHigh     = "emph_high";
inline constexpr const char* emphHighFreq = "emph_high_freq";

// Cassette (the IDs of 1.0's tape where they mean the same)
inline constexpr const char* tapeOn         = "tape_on";
inline constexpr const char* tapeType       = "tape_type";
inline constexpr const char* tapeDeck       = "tape_deck";
inline constexpr const char* tapeDrive      = "tape_drive";       // REC LEVEL
inline constexpr const char* tapeBias       = "tape_bias";
inline constexpr const char* tapeWow        = "tape_wow";
inline constexpr const char* tapeFlutter    = "tape_flutter";
inline constexpr const char* tapeWear       = "tape_wear";
inline constexpr const char* tapeAzimuth    = "tape_azimuth";
inline constexpr const char* tapeNoise      = "tape_noise";       // HISS
inline constexpr const char* tapeGeneration = "tape_generation";

// Codec
inline constexpr const char* codecOn       = "codec_on";
inline constexpr const char* bitrate       = "bitrate";
inline constexpr const char* block         = "block";
inline constexpr const char* autoBandwidth = "bandwidth_auto";
inline constexpr const char* bandwidth     = "bandwidth";
inline constexpr const char* jointStereo   = "joint_stereo";
inline constexpr const char* jitter        = "jitter";
inline constexpr const char* packetLoss    = "packet_loss";
inline constexpr const char* lossMode      = "loss_mode";
inline constexpr const char* removed       = "hear_removed";

/** The hiss control turns the hiss off at its lowest position. */
inline constexpr float noiseOffDb = -100.0f;

/** The hiss of a new instance: a ferric tape without noise reduction (54 - 60 dB(A) below the
    reference level in published measurements, about 57 dB(A); unweighted some 3 dB more). */
inline constexpr float defaultHissDb = -72.0f;

juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

/** Choice lists, shared by the parameters and the GUI. */
juce::StringArray chainChoices();
juce::StringArray tapeTypeChoices();
juce::StringArray deckChoices();
juce::StringArray generationChoices();
juce::StringArray blockChoices();
juce::StringArray lossModeChoices();

/** Sessions and presets of Slitage 1.x: their Signal Chain was one of six orders of tube, tape and
    codec. The cassette keeps its place relative to the codec. */
float chainFromVersion1 (float oldIndex) noexcept;

/** Fast, allocation-free access to the raw parameter values from the audio thread. */
struct Pointers
{
    void init (juce::AudioProcessorValueTreeState& state);

    /** Everything the engine needs, read from the current parameter values. */
    dsp::EngineParams read() const noexcept;

    std::atomic<float>* input = nullptr;
    std::atomic<float>* output = nullptr;
    std::atomic<float>* mix = nullptr;
    std::atomic<float>* bypass = nullptr;
    std::atomic<float>* chain = nullptr;
    std::atomic<float>* emphLow = nullptr;
    std::atomic<float>* emphLowFreq = nullptr;
    std::atomic<float>* emphHigh = nullptr;
    std::atomic<float>* emphHighFreq = nullptr;
    std::atomic<float>* tapeOn = nullptr;
    std::atomic<float>* tapeType = nullptr;
    std::atomic<float>* tapeDeck = nullptr;
    std::atomic<float>* tapeDrive = nullptr;
    std::atomic<float>* tapeBias = nullptr;
    std::atomic<float>* tapeWow = nullptr;
    std::atomic<float>* tapeFlutter = nullptr;
    std::atomic<float>* tapeWear = nullptr;
    std::atomic<float>* tapeAzimuth = nullptr;
    std::atomic<float>* tapeNoise = nullptr;
    std::atomic<float>* tapeGeneration = nullptr;
    std::atomic<float>* codecOn = nullptr;
    std::atomic<float>* bitrate = nullptr;
    std::atomic<float>* block = nullptr;
    std::atomic<float>* autoBandwidth = nullptr;
    std::atomic<float>* bandwidth = nullptr;
    std::atomic<float>* jointStereo = nullptr;
    std::atomic<float>* jitter = nullptr;
    std::atomic<float>* packetLoss = nullptr;
    std::atomic<float>* lossMode = nullptr;
    std::atomic<float>* removed = nullptr;
};

// Typed values (also used by the GUI and the tests). The number is read from its first sign or digit on,
// with a Unicode minus or a dash for minus and a decimal comma for the point; the unit may follow.
juce::String numberIn (const juce::String& text);
bool hasNumber (const juce::String& text);
float parseNumber (const juce::String& text);
float parseHz (const juce::String& text);     // a k multiplies by 1000: "4k", "4,5 kHz"
float parseKbps (const juce::String& text);   // "128k" is 128 kbit/s; thousands without a k are bit/s

// Formatting helpers (also used by the GUI)
juce::String formatHz (float hz);
juce::String formatDb (float db, bool withSign);
juce::String formatKbps (float kbps);
juce::String formatPercent (float pct);
juce::String formatArcmin (float arcmin);     // "+6′", "-2.5′"
juce::String formatHiss (float dbfs);         // "-72 dBFS", "Off"
} // namespace slitage::params
