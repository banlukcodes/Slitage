#include "AnalogSections.h"

#include <tuple>

namespace slitage::dsp
{
namespace
{
    bool silent (const Ramp& r) noexcept   { return r.isSettled() && exactly (r.value, 0.0); }

    void retarget (Ramp& r, double t, int samples) noexcept
    {
        if (! exactly (t, r.target))
            r.setTarget (t, samples);
    }
}

//==============================================================================
double OversampledSection::prepareOversampling (double sampleRate, int maxBlockSize, int numChannels)
{
    fs = sampleRate;
    maxBlock = std::max (1, maxBlockSize);
    numCh = std::clamp (numChannels, 1, 2);

    // 4x at 44.1/48 kHz, 2x at 88.2/96 kHz, none at 176.4/192 kHz: the stages always run at 176-192 kHz.
    const int order = fs > 100000.0 ? 0 : (fs > 50000.0 ? 1 : 2);
    factor = 1 << order;
    oversampling = std::make_unique<juce::dsp::Oversampling<float>> ((size_t) numCh, (size_t) order,
                                                                     juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple,
                                                                     true,    // maximum quality (steepest filters)
                                                                     true);   // integer latency
    oversampling->initProcessing ((size_t) maxBlock);
    osRate = fs * factor;
    fadeSamples = std::max (1, (int) std::lround (0.010 * osRate));
    wetRamp.assign ((size_t) (maxBlock * factor), 0.0f);
    return osRate;
}

void OversampledSection::prepareAlignment (int maxStageDelaySamples, int stageDelaySamples)
{
    osLatency = (int) std::lround (oversampling->getLatencyInSamples());
    const int maxLatency = osLatency + std::max (maxStageDelaySamples, stageDelaySamples);

    for (int c = 0; c < 2; ++c)
    {
        dryDelay[(size_t) c].assign ((size_t) std::max (1, maxLatency), 0.0f);
        scratch[(size_t) c].assign ((size_t) maxBlock, 0.0f);
    }

    emphasis.prepare (fs, maxLatency, maxBlock);
    setStageDelay (stageDelaySamples);
}

void OversampledSection::setStageDelay (int stageDelaySamples) noexcept
{
    latency = osLatency + stageDelaySamples;
    ringLength = std::clamp (latency, 1, (int) dryDelay[0].size());
    emphasis.setDelay (latency);

    for (auto& d : dryDelay)
        std::fill (d.begin(), d.end(), 0.0f);

    dryWrite = 0;
}

void OversampledSection::resetOversampling (bool audible) noexcept
{
    if (oversampling != nullptr)
        oversampling->reset();

    emphasis.reset();
    active.reset (audible ? 1.0 : 0.0);

    for (auto& d : dryDelay)
        std::fill (d.begin(), d.end(), 0.0f);

    dryWrite = 0;
}

void OversampledSection::updateActive (const Ramp& wet) noexcept
{
    const bool audible = wet.target > 0.0 || wet.value > 0.0;
    retarget (active, audible ? 1.0 : 0.0, std::max (1, fadeSamples / factor));
}

//==============================================================================
void TapeSection::prepare (double sampleRate, int maxBlockSize, int numChannels)
{
    const double rate = prepareOversampling (sampleRate, maxBlockSize, numChannels);
    stage.setLowLatency (lowLatency);
    stage.prepare (rate, sampleRate, numCh);
    prepareAlignment (stage.getDelaySamplesFor (false) / factor, stage.getDelaySamples() / factor);
    reset();
}

void TapeSection::reset()
{
    applied = wanted;
    stage.setSettings (applied);
    stage.reset();
    wet.reset (wantedOn ? 1.0 : 0.0);
    resetOversampling (wantedOn);
}

void TapeSection::setLowLatency (bool low) noexcept
{
    if (low == lowLatency)
        return;

    lowLatency = low;
    stage.setLowLatency (low);

    if (oversampling != nullptr)
        setStageDelay (stage.getDelaySamples() / factor);
}

void TapeSection::setSettings (bool on, const TapeSettings& s) noexcept
{
    wantedOn = on;
    wanted = s;
}

void TapeSection::updateTargets() noexcept
{
    // A new tape, deck or number of generations is put in while the section is silent
    auto structure = [] (const TapeSettings& s) { return std::make_tuple (s.type, s.deck, s.generations); };

    if (structure (wanted) != structure (applied) && silent (wet))
    {
        applied.type = wanted.type;
        applied.deck = wanted.deck;
        applied.generations = wanted.generations;
    }

    const bool dip = structure (wanted) != structure (applied);
    const auto kept = applied;
    applied = wanted;
    applied.type = kept.type;
    applied.deck = kept.deck;
    applied.generations = kept.generations;
    stage.setSettings (applied);

    retarget (wet, wantedOn && ! dip ? 1.0 : 0.0, fadeSamples);
    updateActive (wet);
}

void TapeSection::process (float* const* data, int numChannels, int numSamples) noexcept
{
    numChannels = std::min (numChannels, numCh);

    for (int pos = 0; pos < numSamples; pos += maxBlock)
    {
        const int n = std::min (maxBlock, numSamples - pos);
        float* chunk[2] = { data[0] + pos, data[numChannels > 1 ? 1 : 0] + pos };
        updateTargets();

        // The record level: a sine at the calibrated level reads 0 dB at REC LEVEL 0 dB
        const double meterGain = wantedOn ? dbToGain (applied.driveDb - applied.calibrationDb - alignmentRmsDbfs) : 0.0;

        processOversampled (chunk, numChannels, n, [this] (float* const* os, int channels, int m)
        {
            for (int i = 0; i < m; ++i)
                wetRamp[(size_t) i] = (float) wet.next();

            // The wow/flutter delay always runs, so the latency stays the same when the tape is off
            stage.process (os, channels, m, wetRamp.data());
        },
        [this, meterGain] (const float* const* toTape, int channels, int m) { recordLevel.add (toTape, channels, m, meterGain); });
    }
}
} // namespace slitage::dsp
