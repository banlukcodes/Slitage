#pragma once

#include "Common.h"

#include <juce_dsp/juce_dsp.h>

#include <array>
#include <atomic>
#include <memory>
#include <vector>

namespace slitage::dsp
{
/** Block lengths of the codec, shortest to longest. 1024 samples at 48 kHz is an AAC long block. */
constexpr int numCodecBlocks = 5;
int codecHop (int blockIndex, double sampleRate) noexcept;    // hop (= coefficients per frame)
int codecMaxHop (double sampleRate) noexcept;
double codecBlockMs (int blockIndex, double sampleRate) noexcept;

/** The lowpass a typical MP3 encoder chooses for a bitrate (LAME's optimum_bandwidth table). */
double autoBandwidthHz (double bitrateKbps, int numChannels) noexcept;

struct CodecSettings
{
    double bitrateKbps = 128.0;    // total for all channels, as codecs are specified
    int blockIndex = numCodecBlocks - 1;
    bool autoBandwidth = true;
    double bandwidthHz = 16000.0;
    bool jointStereo = true;
    double jitter = 0.0;           // 0..1
    double packetLoss = 0.0;       // 0..1, share of lost frames
    bool packetRepeat = false;     // false: lost frames are gaps, true: the last frame is repeated
    bool listenRemoved = false;    // true: hear what the codec throws away
};

//==============================================================================
/** What the display shows about the latest frame. Levels are band energies in dB relative to a
    full-scale sine: signalDb what came in (the lowpass's share included), decodedDb what the decoder
    gets back (the quantised coefficients, 0 above the lowpass and in bands that were not coded),
    maskDb the noise the band may carry, noiseDb the noise it does carry. */
struct CodecFrameInfo
{
    static constexpr int maxBands = 96;

    bool active = false;
    int numBands = 0;
    std::array<float, maxBands + 1> edgeHz {};
    std::array<float, maxBands> signalDb {}, decodedDb {}, maskDb {}, noiseDb {};
    std::array<uint8_t, maxBands> coded {};
    float bitsUsed = 0.0f, bitsBudget = 0.0f, offsetDb = 0.0f, bandwidthHz = 0.0f, reservoir = 0.0f;
    bool midSide = false, lost = false;
    int hop = 0;
    double sampleRate = 48000.0;
};

/** Lock-free single-producer / single-consumer triple buffer. */
class CodecInfoExchange
{
public:
    CodecFrameInfo& beginWrite() noexcept   { return frames[(size_t) back]; }

    void endWrite() noexcept
    {
        const int previous = middle.exchange (back | newFlag, std::memory_order_acq_rel);
        back = previous & indexMask;
    }

    const CodecFrameInfo* read() noexcept
    {
        if ((middle.load (std::memory_order_acquire) & newFlag) == 0)
            return nullptr;

        const int previous = middle.exchange (front, std::memory_order_acq_rel);
        front = previous & indexMask;
        return &frames[(size_t) front];
    }

private:
    static constexpr int newFlag = 4, indexMask = 3;
    std::array<CodecFrameInfo, 3> frames {};
    std::atomic<int> middle { 1 };
    int front = 0, back = 2;
};

//==============================================================================
/** Tables for one block length: windows, twiddles, critical-band partitions, spreading,
    threshold in quiet and scale-factor bands. */
struct CodecLayout
{
    int hop = 0, frame = 0;
    double sampleRate = 48000.0;
    std::unique_ptr<juce::dsp::FFT> fft;

    std::vector<std::complex<float>> analysisTwiddle;    // window * e^{-i pi n / N}
    std::vector<std::complex<double>> mdctTwiddle;       // e^{-i pi/M n0 (k + 1/2)}
    std::vector<std::complex<float>> synthesisPre;       // e^{+i 2 pi n0 k / N}
    std::vector<std::complex<float>> synthesisPost;      // 4 * window * e^{+i pi (n + n0) / N}
    std::vector<double> lineHz;

    // Psychoacoustic partitions (about 1/3 Bark)
    int numPartitions = 0;
    std::vector<int> partStart;                          // numPartitions + 1
    std::vector<int> lineToPartition;
    std::vector<double> partBark, partAth, spreadNorm, spread;   // spread: numPartitions^2, row = maskee

    // Scale-factor bands
    int numBands = 0;
    std::vector<int> bandStart;                          // numBands + 1

    double fullScaleBinPower = 1.0;                      // |Y|^2 of a full-scale sine at a bin centre

    void build (int hopSize, double sampleRate);
};

/** One perceptual transform coder + decoder for one block length (all channels), as a real-time
    effect: MDCT analysis, psychoacoustic model, rate control and quantisation, then decoding. */
class CodecCore
{
public:
    void prepare (int maxHop, int numChannels);
    void configure (const CodecLayout&) noexcept;   // new block length, clears the state
    void setSettings (const CodecSettings& s, int channels) noexcept   { settings = s; numCh = channels; }

    /** Writes the decoded signal, delayed by exactly `alignTo` samples (>= 2 * hop). */
    void process (const float* const* in, float* const* out, int numSamples, int alignTo) noexcept;

    const CodecLayout* getLayout() const noexcept   { return layout; }

    /** Set when a frame was finished; the stage publishes it. */
    CodecFrameInfo lastInfo;
    bool infoReady = false;

    /** Testing hook: skip quantisation (the transform alone must reconstruct perfectly). */
    bool bypassQuantisation = false;

private:
    void processFrame() noexcept;
    void psychoacoustics (int c) noexcept;
    double quantiseAll (double offsetDb, bool write) noexcept;

    struct Channel
    {
        std::vector<float> frameIn, ready, tail, post;
        std::vector<double> X, power, thrLine, magPrev1, magPrev2, phasePrev1, phasePrev2, thrPrevPart;
        std::vector<double> Xq, lastXq, bandEnergy, bandAllowed, bandNoise;
        std::vector<std::complex<double>> spectrum;
        std::vector<uint8_t> bandCoded;
        int postWrite = 0;
        int framesSeen = 0;
    };

    const CodecLayout* layout = nullptr;
    CodecSettings settings;
    int numCh = 2, maxHopSize = 1024, hopPos = 0;
    std::array<Channel, 2> ch;
    std::vector<std::complex<float>> fftIn, fftOut;
    std::vector<double> partEnergy, partWeighted, partThr;

    double reservoir = 0.0;
    bool midSide = false, lostState = false;
    Random rng { 0xC0DEC0DEull };
    int bandwidthLine = 0;
    std::array<double, CodecFrameInfo::maxBands> removedEnergy {};   // for the display: what the lowpass took
};

//==============================================================================
/** The codec as a stage of the plug-in: keeps the latency constant for every block length,
    crossfades seamlessly when the block length changes or the codec is switched on/off. */
class CodecStage
{
public:
    void prepare (double sampleRate, int maxBlockSize, int numChannels);
    void reset();

    void setSettings (const CodecSettings&, bool enabled) noexcept;
    void process (float* const* data, int numChannels, int numSamples) noexcept;

    int getLatencySamples() const noexcept   { return latency; }
    double getSampleRate() const noexcept    { return fs; }

    CodecInfoExchange info;

    /** Testing hooks */
    CodecCore& core (int i) noexcept         { return cores[(size_t) i]; }
    bool isRunning() const noexcept          { return current >= 0; }

private:
    void startTransition (int wantedBlock) noexcept;

    double fs = 48000.0;
    int latency = 2048, maxBlock = 512, numCh = 2;
    std::array<CodecLayout, numCodecBlocks> layouts;
    std::array<CodecCore, 2> cores;
    std::array<int, 2> coreBlock { { -1, -1 } };

    std::array<std::vector<float>, 2> dryRing, inBuf, dryBuf;
    std::array<std::array<std::vector<float>, 2>, 2> coreOut;
    int dryWrite = 0;

    CodecSettings settings;
    bool enabled = false;

    // Transition state: current/next source (-1 = dry, 0/1 = core)
    int current = -1, next = -2;
    int warmup = 0, fadeLength = 960;
    double fade = 0.0;
    Smoother removedMix;
};
} // namespace slitage::dsp
