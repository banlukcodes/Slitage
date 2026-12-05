#include "AnalogSections.h"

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
void TubeSection::prepare (double sampleRate, int maxBlockSize, int numChannels)
{
    const double rate = prepareOversampling (sampleRate, maxBlockSize, numChannels);
    stage.prepare (rate, numCh);
    power.prepare (rate, numCh);

    for (int c = 0; c < 2; ++c)
    {
        align[(size_t) c].assign ((size_t) PowerStage::delaySamples, 0.0f);
        powerOut[(size_t) c].assign ((size_t) (maxBlock * factor), 0.0f);
    }

    prepareAlignment (PowerStage::delaySamples / factor, PowerStage::delaySamples / factor);
    reset();
}

void TubeSection::reset()
{
    applied = wanted;
    applySettings();
    stage.reset();
    power.reset();
    wet.reset (wantedOn ? 1.0 : 0.0);
    running = false;

    for (auto& a : align)
        std::fill (a.begin(), a.end(), 0.0f);

    alignPos = 0;
    resetOversampling (wantedOn);
}

void TubeSection::setSettings (bool on, const TubeSettings& s) noexcept
{
    wantedOn = on;
    wanted = s;
}

void TubeSection::updateTargets() noexcept
{
    // A new tube type is fitted while the section is silent
    if (wanted.type != applied.type && silent (wet))
        applied.type = wanted.type;

    const bool dip = wanted.type != applied.type;
    applied.driveDb = wanted.driveDb;
    applied.bias = wanted.bias;
    applied.calibrationDb = wanted.calibrationDb;
    applySettings();

    retarget (wet, wantedOn && ! dip ? 1.0 : 0.0, fadeSamples);
    updateActive (wet);
}

void TubeSection::applySettings() noexcept
{
    // The stage of the other kind keeps its last settings until it is chosen again
    if (isPowerTube (applied.type))
        power.setSettings (applied);
    else
        stage.setSettings (applied);
}

void TubeSection::process (float* const* data, int numChannels, int numSamples) noexcept
{
    numChannels = std::min (numChannels, numCh);

    for (int pos = 0; pos < numSamples; pos += maxBlock)
    {
        const int n = std::min (maxBlock, numSamples - pos);
        float* chunk[2] = { data[0] + pos, data[numChannels > 1 ? 1 : 0] + pos };
        updateTargets();

        // The meter reads the signal at the grid (after the pre-emphasis): a sine with peak swing equal
        // to the bias is 0 VU.
        const double vuScale = wantedOn ? 1.4142135623730951 * TubeStage::gridSwingPerUnit (applied.driveDb)
                                              * dbToGain (-applied.calibrationDb)
                                        : 0.0;

        processOversampled (chunk, numChannels, n, [this] (float* const* os, int channels, int m)
        {
            for (int i = 0; i < m; ++i)
                wetRamp[(size_t) i] = (float) wet.next();

            // The tube is skipped while it is silent and starts from rest when it comes back
            const bool now = wetRamp[0] > 0.0f || wetRamp[(size_t) m - 1] > 0.0f;
            const bool powerTube = isPowerTube (applied.type);

            if (now && ! running)
            {
                if (powerTube)
                    power.reset();
                else
                    stage.reset();
            }

            running = now;
            const bool fromPower = running && powerTube;

            if (fromPower)
            {
                float* out[2] = { powerOut[0].data(), powerOut[1].data() };
                power.process (os, out, channels, m);
            }
            else if (running)
            {
                stage.process (os, channels, m, wetRamp.data());
            }

            // Everything passes the delay line. The output tubes' output is already as late, and fades
            // against what comes out of the line: their input, delayed.
            constexpr int length = PowerStage::delaySamples;
            int p = alignPos;

            for (int c = 0; c < channels; ++c)
            {
                auto& line = align[(size_t) c];
                p = alignPos;

                for (int i = 0; i < m; ++i)
                {
                    const float delayed = line[(size_t) p];
                    line[(size_t) p] = os[c][i];

                    if (++p == length)
                        p = 0;

                    os[c][i] = fromPower ? (float) (delayed + wetRamp[(size_t) i] * ((double) powerOut[(size_t) c][(size_t) i] - delayed))
                                         : delayed;
                }
            }

            alignPos = p;
        },
        [this, vuScale] (const float* const* atGrid, int channels, int m) { vu.add (atGrid, channels, m, vuScale); });
    }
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
    // A new speed is threaded while the section is silent
    if (wanted.speed != applied.speed && silent (wet))
        applied.speed = wanted.speed;

    const bool dip = wanted.speed != applied.speed;
    const auto speed = applied.speed;
    applied = wanted;
    applied.speed = speed;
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

        processOversampled (chunk, numChannels, n, [this] (float* const* os, int channels, int m)
        {
            for (int i = 0; i < m; ++i)
                wetRamp[(size_t) i] = (float) wet.next();

            // The wow/flutter delay always runs, so the latency stays the same when the tape is off
            stage.process (os, channels, m, wetRamp.data());
        },
        [] (const float* const*, int, int) {});
    }
}
} // namespace slitage::dsp
