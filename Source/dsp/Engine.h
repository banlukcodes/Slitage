#pragma once

#include "AnalogSections.h"
#include "Codec.h"
#include "Metering.h"

#include <array>
#include <atomic>

namespace slitage::dsp
{
/** The three sections of the chain. */
enum class Section { tube = 0, tape, codec };

/** Every order of the three sections, in the order of the Signal Chain parameter. The first four are
    the orders of version 1.0, so saved settings keep their chain. */
inline constexpr int numChainOrders = 6;
inline constexpr std::array<std::array<Section, 3>, numChainOrders> chainOrders { {
    { { Section::tube,  Section::tape,  Section::codec } },
    { { Section::tape,  Section::tube,  Section::codec } },
    { { Section::codec, Section::tube,  Section::tape  } },
    { { Section::codec, Section::tape,  Section::tube  } },
    { { Section::tube,  Section::codec, Section::tape  } },
    { { Section::tape,  Section::codec, Section::tube  } } } };

/** The index in chainOrders of an order (-1 if it is not one). */
int chainIndexOf (const std::array<Section, 3>& order) noexcept;

struct EngineParams
{
    double inputDb = 0.0;      // drives everything after it
    double outputDb = 0.0;
    double mix = 1.0;          // 0 = dry, 1 = processed
    bool bypass = false;       // the aligned dry signal (same latency, so nothing jumps in time)
    int chain = 0;             // index into chainOrders
    bool tubeOn = true, tapeOn = true, codecOn = true;

    /** Low latency, for recording and monitoring through the tube and the tape: the codec is taken out
        of the chain (it needs a whole frame, 43 ms at 48 kHz) and the tape's wow/flutter delay is
        shortened. A different latency, so it is a mode, not a parameter: switching mutes for a moment. */
    bool lowLatency = false;

    /** Calibration: the level in dBFS that the tube and the tape treat as 0 VU (EBU R68: -18, SMPTE
        RP155: -20). A tone at this level behaves as the alignment tone does at -18 dBFS. A studio
        setting, like the latency mode. */
    double calibrationDbfs = alignmentRmsDbfs;

    /** Pre-emphasis before the tube and the tape, and the exact de-emphasis after each. */
    EmphasisSettings emphasis;

    TubeSettings tube;
    TapeSettings tape;
    CodecSettings codec;
};

/** The whole plug-in without parameters and GUI: input gain, the three sections in any order, then mix
    and output gain. The latency is the same for every order and setting; only the latency mode changes it. */
class Engine
{
public:
    void prepare (double sampleRate, int maxBlockSize, int numChannels);
    void reset();

    void setParams (const EngineParams& p) noexcept   { params = p; }
    void process (float* const* data, int numChannels, int numSamples) noexcept;

    /** The latency now: the sum of the sections' latencies in the applied mode. */
    int getLatencySamples() const noexcept   { return latency; }

    /** The latency in either mode (valid after prepare()). */
    int getLatencySamplesFor (bool low) const noexcept;

    /** The latency mode the audio runs in now (it follows a change after a short mute). */
    bool isLowLatencyApplied() const noexcept   { return appliedLowLatency; }
    double getSampleRate() const noexcept    { return fs; }

    /** The order the audio runs through now (it follows a change after a short fade). */
    int getAppliedChain() const noexcept     { return appliedChain; }

    TubeSection tube;
    TapeSection tape;
    CodecStage codec;

    /** The tape's input and output, for the oscilloscope. */
    ScopeTap tapeScope;

    /** The codec's input and output in stereo, for the goniometer. */
    GonioTap codecGonio;

    /** Levels for the meters (linear). Peaks hold the maximum until the GUI takes them. */
    struct Meters
    {
        std::atomic<float> inPeak { 0.0f }, inRms { 0.0f }, outPeak { 0.0f }, outRms { 0.0f };
    };

    Meters meters;

private:
    void processChunk (float* const* data, int numChannels, int numSamples) noexcept;
    void applyLatencyMode (bool low) noexcept;

    double fs = 48000.0;
    int maxBlock = 512, numCh = 2, latency = 0, fadeSamples = 480;
    EngineParams params;

    // Changing the order: fade the processed signal out, change, wait until everything in the
    // pipeline went through the new order, fade back in.
    int appliedChain = 0;
    Ramp gate;
    int orderWait = 0;

    // Changing the latency mode: mute everything (the dry path changes its delay too), switch, wait
    // until the new pipeline is full, unmute.
    bool appliedLowLatency = false;
    Ramp modeGate;
    int modeWait = 0;

    Smoother sIn, sOut, sMix, sBypass;
    std::array<std::vector<float>, 2> dryRing, dryBuf;
    int dryWrite = 0, ringLength = 1;
    double inMs = 0.0, outMs = 0.0;
};
} // namespace slitage::dsp
