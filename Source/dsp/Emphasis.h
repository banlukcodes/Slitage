#pragma once

#include "Filters.h"

#include <array>
#include <cstdint>
#include <vector>

namespace slitage::dsp
{
/** Which frequencies drive the tube and the tape harder: a low and a high shelf. */
struct EmphasisSettings
{
    double lowDb = 0.0, lowHz = 120.0;      // low shelf, -12 ... +12 dB at 30 ... 500 Hz
    double highDb = 0.0, highHz = 4000.0;   // high shelf, -12 ... +12 dB at 1 ... 12 kHz

    bool isFlat() const noexcept   { return exactly (lowDb, 0.0) && exactly (highDb, 0.0); }

    bool operator== (const EmphasisSettings& o) const noexcept
    {
        return exactly (lowDb, o.lowDb) && exactly (lowHz, o.lowHz) && exactly (highDb, o.highDb) && exactly (highHz, o.highHz);
    }
};

/** Pre-emphasis before a non-linear stage and the exact de-emphasis after it, as on tape machines and
    broadcast links.

    - The pre-emphasis is a low and a high shelf (RBJ cookbook, slope S = 1), scaled to unity gain at
      1 kHz, so the alignment tone drives the stage as it did without emphasis.
    - The de-emphasis is its exact inverse: the shelves are minimum phase. Where the stage is linear the
      response stays flat. The emphasis changes only which frequencies saturate first, and colours the
      stage's distortion and noise on the way out (a high boost before means less hiss after).
    - Changes are smoothed (30 ms) and the coefficients follow every 16 samples. The de-emphasis takes
      the pre-emphasis's coefficients delayed by the stage's latency, and both are direct form I, whose
      state does not depend on the coefficients: around a linear stage the pair cancels exactly, also
      while the controls move.
    - With both shelves at 0 dB the filters are skipped and the signal passes bit-exact. Their memory
      keeps following the signal, so they start again without a click. */
class Emphasis
{
public:
    static constexpr double referenceHz = 1000.0;
    static constexpr double shelfQ = 0.70710678118654752;   // S = 1: the steepest shelf without overshoot

    struct Pair
    {
        BiquadCoeffs low, high;   // low shelf (with the 1 kHz scaling), high shelf
        bool identity = true;
    };

    /** The pre-emphasis for these settings at the sample rate fs. */
    static Pair designPair (double fs, const EmphasisSettings&) noexcept;

    /** The pre-emphasis's gain in dB at frequency f (the de-emphasis is the negative of it). */
    static double gainDb (double fs, const EmphasisSettings&, double f) noexcept;

    /** maxDelaySamples: the longest stage delay between pre() and de(). */
    void prepare (double sampleRate, int maxDelaySamples, int maxBlockSize);
    void reset() noexcept;

    /** The stage's delay between pre() and de(), in samples (at most the one prepared for). Call it
        while the output is muted: a change while the emphasis is on is not seamless. */
    void setDelay (int samples) noexcept;

    void setSettings (const EmphasisSettings& s) noexcept   { target = s; }

    /** Before the stage and after it, with the same number of samples. */
    void pre (float* const* data, int numChannels, int numSamples) noexcept;
    void de (float* const* data, int numChannels, int numSamples) noexcept;

    /** False while the filters are skipped (the signal passes bit-exact). */
    bool isActive() const noexcept   { return active; }

private:
    static constexpr int step = 16;

    using State = std::array<std::array<BiquadStateDf1, 2>, 2>;   // [channel][low shelf, high shelf]

    Pair nextPair() noexcept;
    void fillRing (const Pair&) noexcept;
    void loadDe (const Pair&) noexcept;
    static void follow (State&, float* const* data, int numChannels, int numSamples) noexcept;

    double fs = 48000.0;
    EmphasisSettings target, computedFor;
    Smoother sLowDb, sHighDb, sLowOctave, sHighOctave;
    Pair prePair, dePair;
    BiquadCoeffs deLow, deHigh;
    std::vector<Pair> ring;   // the pre-emphasis of each step, until the de-emphasis has used it
    int64_t preTime = 0, deTime = 0, lastShaped = -1;   // lastShaped: the start of the last step that was not flat
    int delay = 0, maxDelay = 0;
    bool active = false, computed = false;
    State preState, deState;
};
} // namespace slitage::dsp
