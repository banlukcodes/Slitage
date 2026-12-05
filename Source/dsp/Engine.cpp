#include "Engine.h"

namespace slitage::dsp
{
namespace
{
    void storeMax (std::atomic<float>& a, float v) noexcept
    {
        float old = a.load (std::memory_order_relaxed);

        while (v > old && ! a.compare_exchange_weak (old, v, std::memory_order_relaxed))
        {
        }
    }

    /** The tube's and the tape's settings with the calibration of the parameters filled in. */
    TubeSettings tubeSettingsOf (const EngineParams& p) noexcept
    {
        auto s = p.tube;
        s.calibrationDb = p.calibrationDbfs - alignmentRmsDbfs;
        return s;
    }

    TapeSettings tapeSettingsOf (const EngineParams& p) noexcept
    {
        auto s = p.tape;
        s.calibrationDb = p.calibrationDbfs - alignmentRmsDbfs;
        return s;
    }
}

int chainIndexOf (const std::array<Section, 3>& order) noexcept
{
    for (int i = 0; i < numChainOrders; ++i)
        if (chainOrders[(size_t) i] == order)
            return i;

    return -1;
}

void Engine::prepare (double sampleRate, int maxBlockSize, int numChannels)
{
    fs = sampleRate;
    maxBlock = std::max (1, maxBlockSize);
    numCh = std::clamp (numChannels, 1, 2);

    appliedLowLatency = params.lowLatency;
    tube.setSettings (params.tubeOn, tubeSettingsOf (params));
    tube.setEmphasis (params.emphasis);
    tube.prepare (fs, maxBlock, numCh);
    tape.setSettings (params.tapeOn, tapeSettingsOf (params));
    tape.setEmphasis (params.emphasis);
    tape.setLowLatency (appliedLowLatency);
    tape.prepare (fs, maxBlock, numCh);
    codec.setSettings (params.codec, params.codecOn);
    codec.prepare (fs, maxBlock, numCh);
    tapeScope.prepare (fs, tape.getLatencySamples());
    codecGonio.prepare (fs, codec.getLatencySamples());

    latency = getLatencySamplesFor (appliedLowLatency);
    fadeSamples = std::max (1, (int) std::lround (0.010 * fs));

    // The aligned dry signal: room for the longer latency of the two modes
    for (int c = 0; c < 2; ++c)
    {
        dryRing[(size_t) c].assign ((size_t) std::max (getLatencySamplesFor (false), getLatencySamplesFor (true)), 0.0f);
        dryBuf[(size_t) c].assign ((size_t) maxBlock, 0.0f);
    }

    ringLength = std::clamp (latency, 1, (int) dryRing[0].size());

    for (auto* s : { &sIn, &sOut, &sMix, &sBypass })
        s->setTime (0.02, fs);

    reset();
}

void Engine::reset()
{
    tube.setSettings (params.tubeOn, tubeSettingsOf (params));
    tube.setEmphasis (params.emphasis);
    tube.reset();
    tape.setSettings (params.tapeOn, tapeSettingsOf (params));
    tape.setEmphasis (params.emphasis);
    tape.reset();
    codec.setSettings (params.codec, params.codecOn);
    codec.reset();
    tapeScope.reset();
    codecGonio.reset();

    appliedChain = std::clamp (params.chain, 0, numChainOrders - 1);
    gate.reset (1.0);
    orderWait = 0;
    modeGate.reset (1.0);
    modeWait = 0;

    sIn.reset (dbToGain (params.inputDb));
    sOut.reset (dbToGain (params.outputDb));
    sMix.reset (params.mix);
    sBypass.reset (params.bypass ? 1.0 : 0.0);

    for (auto& r : dryRing)
        std::fill (r.begin(), r.end(), 0.0f);

    dryWrite = 0;
    inMs = outMs = 0.0;
}

int Engine::getLatencySamplesFor (bool low) const noexcept
{
    return tube.getLatencySamples() + tape.getLatencySamplesFor (low) + (low ? 0 : codec.getLatencySamples());
}

void Engine::applyLatencyMode (bool low) noexcept
{
    appliedLowLatency = low;
    tape.setLowLatency (low);

    if (! low)
        codec.reset();   // it did not run in low latency: it starts again from silence

    latency = getLatencySamplesFor (low);
    ringLength = std::clamp (latency, 1, (int) dryRing[0].size());

    for (auto& r : dryRing)
        std::fill (r.begin(), r.end(), 0.0f);

    dryWrite = 0;
    tapeScope.setLatency (tape.getLatencySamples());
}

void Engine::process (float* const* data, int numChannels, int numSamples) noexcept
{
    numChannels = std::clamp (numChannels, 1, numCh);

    for (int pos = 0; pos < numSamples; pos += maxBlock)
    {
        const int len = std::min (maxBlock, numSamples - pos);
        float* chunk[2] = { data[0] + pos, data[numChannels > 1 ? 1 : 0] + pos };
        processChunk (chunk, numChannels, len);
    }
}

void Engine::processChunk (float* const* data, int numChannels, int n) noexcept
{
    // ---- the order of the sections
    const int wantedChain = std::clamp (params.chain, 0, numChainOrders - 1);

    if (wantedChain != appliedChain)
    {
        if (gate.isSettled() && exactly (gate.value, 0.0))
        {
            appliedChain = wantedChain;
            orderWait = latency;
        }
        else if (! exactly (gate.target, 0.0))
        {
            gate.setTarget (0.0, fadeSamples);
        }
    }
    else if (orderWait <= 0 && ! exactly (gate.target, 1.0))
    {
        gate.setTarget (1.0, fadeSamples);
    }

    // ---- the latency mode
    if (params.lowLatency != appliedLowLatency)
    {
        if (modeGate.isSettled() && exactly (modeGate.value, 0.0))
        {
            applyLatencyMode (params.lowLatency);
            modeWait = latency;
        }
        else if (! exactly (modeGate.target, 0.0))
        {
            modeGate.setTarget (0.0, fadeSamples);
        }
    }
    else if (modeWait <= 0 && ! exactly (modeGate.target, 1.0))
    {
        modeGate.setTarget (1.0, fadeSamples);
    }

    tube.setSettings (params.tubeOn, tubeSettingsOf (params));
    tube.setEmphasis (params.emphasis);
    tape.setSettings (params.tapeOn, tapeSettingsOf (params));
    tape.setEmphasis (params.emphasis);
    codec.setSettings (params.codec, params.codecOn);

    // ---- aligned dry signal; clean the input (a NaN must never reach the filters)
    const int L = ringLength;
    double inPeak = 0.0, inSum = 0.0;

    for (int c = 0; c < numChannels; ++c)
    {
        auto& ring = dryRing[(size_t) c];
        int w = dryWrite;

        for (int i = 0; i < n; ++i)
        {
            float x = data[c][i];

            if (! std::isfinite (x))
                x = data[c][i] = 0.0f;

            dryBuf[(size_t) c][(size_t) i] = ring[(size_t) w];
            ring[(size_t) w] = x;

            if (++w >= L)
                w = 0;
        }
    }

    dryWrite = (dryWrite + n) % L;

    // ---- input gain
    const double inTarget = dbToGain (params.inputDb);

    for (int i = 0; i < n; ++i)
    {
        const double g = sIn.next (inTarget);

        for (int c = 0; c < numChannels; ++c)
        {
            const double x = data[c][i] * g;
            data[c][i] = (float) x;
            inPeak = std::max (inPeak, std::abs (x));
            inSum += x * x;
        }
    }

    // ---- the three sections, in the chosen order
    for (const auto section : chainOrders[(size_t) appliedChain])
    {
        switch (section)
        {
            case Section::tube:
                tube.process (data, numChannels, n);
                break;

            case Section::tape:
                tapeScope.writeInput (data, numChannels, n);
                tape.process (data, numChannels, n);
                tapeScope.writeOutput (data, numChannels, n);
                break;

            case Section::codec:
                if (appliedLowLatency)
                    break;   // out of the chain: a frame takes longer than this mode allows

                codecGonio.writeInput (data, numChannels, n);
                codec.process (data, numChannels, n);
                codecGonio.writeOutput (data, numChannels, n);
                break;
        }
    }

    // ---- mix and output
    const double outTarget = dbToGain (params.outputDb);
    const double mixTarget = std::clamp (params.mix, 0.0, 1.0);
    const double bypassTarget = params.bypass ? 1.0 : 0.0;
    double outPeak = 0.0, outSum = 0.0;

    for (int i = 0; i < n; ++i)
    {
        const double g = gate.next();
        const double m = modeGate.next();
        const double mix = sMix.next (mixTarget);
        const double out = sOut.next (outTarget);
        const double byp = sBypass.next (bypassTarget);

        for (int c = 0; c < numChannels; ++c)
        {
            const double dry = dryBuf[(size_t) c][(size_t) i];
            const double wet = dry + g * ((double) data[c][i] - dry);
            double y = (dry + mix * (wet - dry)) * out;
            y += byp * (dry - y);
            y *= m;
            data[c][i] = (float) y;
            outPeak = std::max (outPeak, std::abs (y));
            outSum += y * y;
        }
    }

    orderWait = std::max (0, orderWait - n);
    modeWait = std::max (0, modeWait - n);

    // ---- meters (RMS with 300 ms integration)
    const double k = 1.0 - std::exp (-(double) n / (0.3 * fs));
    inMs += k * (inSum / (n * numChannels) - inMs);
    outMs += k * (outSum / (n * numChannels) - outMs);
    storeMax (meters.inPeak, (float) inPeak);
    storeMax (meters.outPeak, (float) outPeak);
    meters.inRms.store ((float) std::sqrt (inMs), std::memory_order_relaxed);
    meters.outRms.store ((float) std::sqrt (outMs), std::memory_order_relaxed);
}
} // namespace slitage::dsp
