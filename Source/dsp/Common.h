#pragma once

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <functional>

namespace slitage::dsp
{
constexpr double pi = 3.14159265358979323846;
constexpr double twoPi = 2.0 * pi;

/** The level everything is calibrated to: a sine with an RMS level of -18 dBFS
    (EBU R68 alignment level, "0 VU"). Its peak amplitude is 10^(-18/20) * sqrt 2. */
constexpr double alignmentRmsDbfs = -18.0;
inline double alignmentPeak() noexcept   { return std::pow (10.0, alignmentRmsDbfs / 20.0) * std::sqrt (2.0); }

/** Exact comparison, for values that are set rather than computed (ramp targets, 0 and 1). */
inline bool exactly (double a, double b) noexcept   { return std::equal_to<double>() (a, b); }

inline double dbToGain (double db) noexcept                  { return std::pow (10.0, db / 20.0); }
inline double gainToDb (double g, double floorDb = -200.0)   { return g > 0.0 ? std::max (floorDb, 20.0 * std::log10 (g)) : floorDb; }
inline double powerToDb (double p, double floorDb = -200.0)  { return p > 0.0 ? std::max (floorDb, 10.0 * std::log10 (p)) : floorDb; }

/** Small, fast and deterministic random generator (xorshift64*), so tests and renders repeat exactly. */
class Random
{
public:
    explicit Random (uint64_t seed = 0x9E3779B97F4A7C15ull) noexcept   { setSeed (seed); }

    void setSeed (uint64_t seed) noexcept
    {
        state = seed != 0 ? seed : 0x9E3779B97F4A7C15ull;
        hasSpare = false;
    }

    uint64_t nextU64() noexcept
    {
        state ^= state >> 12;
        state ^= state << 25;
        state ^= state >> 27;
        return state * 2685821657736338717ull;
    }

    /** Uniform in [0, 1). */
    double uniform() noexcept   { return (double) (nextU64() >> 11) * (1.0 / 9007199254740992.0); }

    /** Uniform in [-1, 1). */
    double bipolar() noexcept   { return uniform() * 2.0 - 1.0; }

    /** Standard normal (Marsaglia polar method). */
    double gaussian() noexcept
    {
        if (hasSpare)
        {
            hasSpare = false;
            return spare;
        }

        double u, v, s;

        do
        {
            u = bipolar();
            v = bipolar();
            s = u * u + v * v;
        } while (s >= 1.0 || exactly (s, 0.0));

        const double f = std::sqrt (-2.0 * std::log (s) / s);
        spare = v * f;
        hasSpare = true;
        return u * f;
    }

private:
    uint64_t state = 1;
    double spare = 0.0;
    bool hasSpare = false;
};

/** One-pole smoother for control values, updated once per sample. */
struct Smoother
{
    double coeff = 0.0, value = 0.0;

    void setTime (double seconds, double sampleRate) noexcept
    {
        coeff = seconds > 0.0 ? std::exp (-1.0 / (seconds * sampleRate)) : 0.0;
    }

    void reset (double v) noexcept          { value = v; }

    double next (double target) noexcept
    {
        value = target + coeff * (value - target);

        // Land exactly on the target: an exponential approach never gets there by itself, and the
        // ever smaller remainder would end up as denormal numbers in the output.
        if (std::abs (value - target) < 1.0e-12)
            value = target;

        return value;
    }
};

/** Linear ramp between 0 and 1, for crossfades that must end exactly. */
struct Ramp
{
    double value = 1.0, step = 0.0, target = 1.0;
    int remaining = 0;

    void reset (double v) noexcept   { value = target = v; remaining = 0; }

    void setTarget (double t, int samples) noexcept
    {
        if (exactly (t, target) && remaining == 0 && exactly (value, t))
            return;

        target = t;
        remaining = std::max (1, samples);
        step = (target - value) / remaining;
    }

    double next() noexcept
    {
        if (remaining > 0)
        {
            value += step;

            if (--remaining == 0)
                value = target;
        }

        return value;
    }

    bool isSettled() const noexcept   { return remaining == 0; }
};

/** Equal-power crossfade gains for t in [0, 1]. */
inline void equalPower (double t, double& from, double& to) noexcept
{
    from = std::cos (t * pi * 0.5);
    to = std::sin (t * pi * 0.5);
}
} // namespace slitage::dsp
