#include "Emphasis.h"

namespace slitage::dsp
{
Emphasis::Pair Emphasis::designPair (double fs, const EmphasisSettings& s) noexcept
{
    Pair p;
    const bool low = ! exactly (s.lowDb, 0.0), high = ! exactly (s.highDb, 0.0);
    p.identity = ! low && ! high;

    if (p.identity)
        return p;

    const double top = 0.45 * fs;

    if (low)
        p.low = design::lowShelf (fs, std::clamp (s.lowHz, 10.0, top), shelfQ, s.lowDb);

    if (high)
        p.high = design::highShelf (fs, std::clamp (s.highHz, 10.0, top), shelfQ, s.highDb);

    // Unity at 1 kHz: the alignment tone drives the stage as it did without emphasis
    const double g = 1.0 / std::abs (p.low.response (referenceHz, fs) * p.high.response (referenceHz, fs));
    p.low.b0 *= g;
    p.low.b1 *= g;
    p.low.b2 *= g;
    return p;
}

double Emphasis::gainDb (double fs, const EmphasisSettings& s, double f) noexcept
{
    const auto p = designPair (fs, s);
    return gainToDb (std::abs (p.low.response (f, fs) * p.high.response (f, fs)));
}

//==============================================================================
void Emphasis::prepare (double sampleRate, int maxDelaySamples, int maxBlockSize)
{
    fs = sampleRate;
    maxDelay = std::max (0, maxDelaySamples);

    for (auto* s : { &sLowDb, &sHighDb, &sLowOctave, &sHighOctave })
        s->setTime (0.03, fs / step);

    // Every step from the oldest one the de-emphasis still needs to the newest the pre-emphasis wrote
    ring.assign ((size_t) ((maxDelay + std::max (1, maxBlockSize)) / step + 4), Pair {});
    reset();
}

void Emphasis::reset() noexcept
{
    sLowDb.reset (target.lowDb);
    sHighDb.reset (target.highDb);
    sLowOctave.reset (std::log2 (target.lowHz));
    sHighOctave.reset (std::log2 (target.highHz));
    computed = false;
    prePair = nextPair();
    fillRing (prePair);
    loadDe (prePair);

    for (auto* state : { &preState, &deState })
        for (auto& channel : *state)
            for (auto& b : channel)
                b.reset();

    preTime = deTime = 0;
    lastShaped = prePair.identity ? -1 : 0;
    active = ! prePair.identity;
}

void Emphasis::setDelay (int samples) noexcept
{
    delay = std::clamp (samples, 0, maxDelay);
    fillRing (prePair);
    loadDe (prePair);
}

Emphasis::Pair Emphasis::nextPair() noexcept
{
    EmphasisSettings s;
    s.lowDb = sLowDb.next (target.lowDb);
    s.highDb = sHighDb.next (target.highDb);
    s.lowHz = std::exp2 (sLowOctave.next (std::log2 (target.lowHz)));
    s.highHz = std::exp2 (sHighOctave.next (std::log2 (target.highHz)));

    if (computed && s == computedFor)
        return prePair;

    computed = true;
    computedFor = s;
    return designPair (fs, s);
}

void Emphasis::fillRing (const Pair& p) noexcept
{
    std::fill (ring.begin(), ring.end(), p);
}

void Emphasis::loadDe (const Pair& p) noexcept
{
    dePair = p;
    deLow = p.low.inverse();
    deHigh = p.high.inverse();
}

void Emphasis::follow (State& state, float* const* data, int numChannels, int numSamples) noexcept
{
    if (numSamples <= 0)
        return;

    for (int c = 0; c < numChannels; ++c)
    {
        auto& st = state[(size_t) c];
        const double last = data[c][numSamples - 1];
        const double beforeLast = numSamples > 1 ? (double) data[c][numSamples - 2] : st[0].x1;

        for (auto& b : st)
            b.passed (last, beforeLast);
    }
}

//==============================================================================
void Emphasis::pre (float* const* data, int numChannels, int numSamples) noexcept
{
    numChannels = std::min (numChannels, 2);

    if (! active)
    {
        if (target.isFlat())
        {
            follow (preState, data, numChannels, numSamples);
            preTime += numSamples;
            return;
        }

        // Start from flat: the gains rise from 0 dB at the corner frequencies set now
        active = true;
        sLowOctave.reset (std::log2 (target.lowHz));
        sHighOctave.reset (std::log2 (target.highHz));
        computed = false;
        prePair = Pair {};
        fillRing (prePair);
        loadDe (prePair);
    }

    for (int i = 0; i < numSamples; ++i, ++preTime)
    {
        if (preTime % step == 0)
        {
            prePair = nextPair();
            ring[(size_t) ((preTime / step) % (int64_t) ring.size())] = prePair;

            if (! prePair.identity)
                lastShaped = preTime;
        }

        for (int c = 0; c < numChannels; ++c)
        {
            auto& st = preState[(size_t) c];
            data[c][i] = (float) st[1].process (prePair.high, st[0].process (prePair.low, (double) data[c][i]));
        }
    }
}

void Emphasis::de (float* const* data, int numChannels, int numSamples) noexcept
{
    numChannels = std::min (numChannels, 2);

    if (! active)
    {
        follow (deState, data, numChannels, numSamples);
        deTime += numSamples;
        return;
    }

    for (int i = 0; i < numSamples; ++i, ++deTime)
    {
        // The coefficients the pre-emphasis used for what arrives now
        if (const int64_t u = deTime - delay; u >= 0 && u % step == 0)
            loadDe (ring[(size_t) ((u / step) % (int64_t) ring.size())]);

        for (int c = 0; c < numChannels; ++c)
        {
            auto& st = deState[(size_t) c];
            data[c][i] = (float) st[0].process (deLow, st[1].process (deHigh, (double) data[c][i]));
        }
    }

    // Skipped again (bit-exact) once the last shaped step has come through
    if (target.isFlat() && exactly (sLowDb.value, 0.0) && exactly (sHighDb.value, 0.0) && prePair.identity
        && deTime - delay - 1 >= lastShaped + step)
        active = false;
}
} // namespace slitage::dsp
