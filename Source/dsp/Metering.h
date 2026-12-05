#pragma once

#include "Common.h"

#include <array>
#include <atomic>
#include <vector>

namespace slitage::dsp
{
/** Collects a level meter's input on the audio thread: the full-wave rectified signal, scaled so that a
    sine at the meter's reference level averages 1 (the average a VU meter reads), and the peaks. The
    display takes both since its last look, so its meter also falls back to rest when the host stops
    sending audio. */
class VuTap
{
public:
    /** Audio thread. gain: the meter's reading of a sine with RMS 1 (0 = section off). */
    void add (const float* const* data, int numChannels, int numSamples, double gain) noexcept
    {
        constexpr double sineAverageToRms = pi / (2.0 * 1.4142135623730951);   // 1.1107
        const double k = gain * sineAverageToRms;

        for (int c = 0; c < 2; ++c)
        {
            const float* x = data[std::min (c, numChannels - 1)];
            double s = 0.0, p = 0.0;

            if (k > 0.0)
            {
                for (int i = 0; i < numSamples; ++i)
                {
                    const double a = std::abs ((double) x[i]);
                    s += a;
                    p = std::max (p, a);
                }
            }

            addTo (sum[(size_t) c], s * k);
            storeMax (peak[(size_t) c], p * gain / 1.4142135623730951);
        }

        count.fetch_add (numSamples, std::memory_order_release);
    }

    /** GUI thread: the highest peak per channel since the last call, scaled so that the peaks of a sine
        at the reference level read 1. */
    void takePeaks (std::array<double, 2>& peaks) noexcept
    {
        for (size_t c = 0; c < 2; ++c)
            peaks[c] = peak[c].exchange (0.0, std::memory_order_relaxed);
    }

    /** GUI thread: the mean input per channel since the last call. Returns the number of samples it
        covers (0: no audio came in). */
    int take (std::array<double, 2>& mean) noexcept
    {
        const int n = count.exchange (0, std::memory_order_acquire);

        for (size_t c = 0; c < 2; ++c)
        {
            const double s = sum[c].exchange (0.0, std::memory_order_relaxed);
            mean[c] = n > 0 ? s / n : 0.0;
        }

        return n;
    }

private:
    static void addTo (std::atomic<double>& a, double v) noexcept
    {
        double old = a.load (std::memory_order_relaxed);

        while (! a.compare_exchange_weak (old, old + v, std::memory_order_relaxed))
        {
        }
    }

    static void storeMax (std::atomic<double>& a, double v) noexcept
    {
        double old = a.load (std::memory_order_relaxed);

        while (v > old && ! a.compare_exchange_weak (old, v, std::memory_order_relaxed))
        {
        }
    }

    std::array<std::atomic<double>, 2> sum {}, peak {};
    std::atomic<int> count { 0 };
};

} // namespace slitage::dsp
