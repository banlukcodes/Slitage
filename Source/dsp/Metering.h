#pragma once

#include "Common.h"

#include <array>
#include <atomic>
#include <vector>

namespace slitage::dsp
{
/** The needle of a VU meter (IEC 60268-17, ANSI C16.5): a moving-coil instrument behind a full-wave
    rectifier, that is, a second-order mechanical system driven by the rectified signal.

    - A sine applied suddenly brings the needle to 99 % of its final deflection in 300 ms, and it
      overshoots by 1.25 % (the standard allows 1 ... 1.5 %).
    - Deflection is proportional to the average rectified voltage, calibrated so that a sine at the
      reference level reads 1 (0 VU). The scale ends at +3 VU (1.413); a stop a little further holds
      the needle, and another holds it at rest. */
class VuBallistics
{
public:
    static constexpr double riseTime = 0.300;     // s to 99 % of the deflection
    static constexpr double overshoot = 0.0125;   // fraction of the deflection
    static constexpr double restStop = 0.0;
    static constexpr double endStop = 1.5;        // +3.5 VU, just past the end of the scale

    /** Damping ratio that gives the overshoot. */
    static double damping() noexcept;

    /** Natural frequency (rad/s) that gives the rise time with that damping. */
    static double naturalFrequency() noexcept;

    void reset (double deflection = 0.0) noexcept   { y = deflection; v = 0.0; }

    /** Moves the needle on by dt seconds while the (rectified, calibrated) input u is held. Exact for
        a held input, so it is the same at the audio rate and at the frame rate of the display. */
    void advance (double u, double dt) noexcept;

    double deflection() const noexcept   { return y; }

    /** Deflection -> VU (dB). */
    static double toVu (double deflection) noexcept   { return gainToDb (deflection, -99.0); }

private:
    double y = 0.0, v = 0.0;
};

/** Collects a VU meter's input on the audio thread: the full-wave rectified signal, scaled so that a
    sine at the meter's reference level averages 1. The display takes the mean since its last look and
    moves the needle with VuBallistics, so the needle also falls back to rest when the host stops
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
            double s = 0.0;

            if (k > 0.0)
                for (int i = 0; i < numSamples; ++i)
                    s += std::abs ((double) x[i]);

            addTo (sum[(size_t) c], s * k);
        }

        count.fetch_add (numSamples, std::memory_order_release);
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

    std::array<std::atomic<double>, 2> sum {};
    std::atomic<int> count { 0 };
};

/** A section's input and output for the oscilloscope (the tape's), in mono (the mean of the channels).
    Written by the audio thread, read by the display. The output is paired with the input that entered
    the section its latency earlier, so the two traces line up in time. */
class ScopeTap
{
public:
    static constexpr int capacity = 1 << 16;   // 1.4 s at 48 kHz, 0.34 s at 192 kHz

    void prepare (double sampleRate, int sectionLatency)
    {
        in.assign ((size_t) capacity, 0.0f);
        out.assign ((size_t) capacity, 0.0f);
        rate.store (sampleRate);
        latency.store (sectionLatency);
        reset();
    }

    void reset() noexcept
    {
        std::fill (in.begin(), in.end(), 0.0f);
        std::fill (out.begin(), out.end(), 0.0f);
        written.store (0);
        pending = 0;
    }

    /** The section's latency changed (the latency mode). */
    void setLatency (int sectionLatency) noexcept   { latency.store (sectionLatency); }

    /** Audio thread, before the section: the block that goes in. */
    void writeInput (const float* const* data, int numChannels, int numSamples) noexcept
    {
        writeMono (in, data, numChannels, numSamples);
    }

    /** Audio thread, after the section: the same block, processed. Publishes both. */
    void writeOutput (const float* const* data, int numChannels, int numSamples) noexcept
    {
        writeMono (out, data, numChannels, numSamples);
        pending += numSamples;
        written.store (pending, std::memory_order_release);
    }

    /** Display: the newest n samples of the output, and the input they came from. Returns the number of
        samples written so far (unchanged: nothing new). Positions before the start read as silence. */
    int64_t read (float* inDest, float* outDest, int n) const noexcept
    {
        const int64_t w = written.load (std::memory_order_acquire);
        const int lat = latency.load (std::memory_order_relaxed);
        n = std::min (n, capacity / 2 - lat);

        for (int k = 0; k < n; ++k)
        {
            const int64_t po = w - n + k, pin = po - lat;
            outDest[k] = po >= 0 ? out[(size_t) (po & (capacity - 1))] : 0.0f;
            inDest[k] = pin >= 0 ? in[(size_t) (pin & (capacity - 1))] : 0.0f;
        }

        return w;
    }

    double getSampleRate() const noexcept   { return rate.load (std::memory_order_relaxed); }

private:
    void writeMono (std::vector<float>& ring, const float* const* data, int numChannels, int numSamples) noexcept
    {
        const float g = numChannels > 1 ? 0.5f : 1.0f;

        for (int i = 0; i < numSamples; ++i)
        {
            const float v = numChannels > 1 ? data[0][i] + data[1][i] : data[0][i];
            ring[(size_t) ((pending + i) & (capacity - 1))] = g * v;
        }
    }

    std::vector<float> in, out;
    std::atomic<int64_t> written { 0 };
    int64_t pending = 0;
    std::atomic<double> rate { 48000.0 };
    std::atomic<int> latency { 0 };
};

/** A section's input and output in stereo, for the goniometer (the codec's). Like ScopeTap, the output
    is paired with the input that entered the section its latency earlier. The display reads everything
    written since its last look, so every sample leaves its trace. */
class GonioTap
{
public:
    static constexpr int capacity = 1 << 16;

    void prepare (double sampleRate, int sectionLatency)
    {
        for (auto* ring : { &inL, &inR, &outL, &outR })
            ring->assign ((size_t) capacity, 0.0f);

        rate.store (sampleRate);
        latency.store (sectionLatency);
        reset();
    }

    void reset() noexcept
    {
        for (auto* ring : { &inL, &inR, &outL, &outR })
            std::fill (ring->begin(), ring->end(), 0.0f);

        written.store (0);
        pending = 0;
    }

    /** Audio thread, before the section. */
    void writeInput (const float* const* data, int numChannels, int numSamples) noexcept
    {
        write (inL, inR, data, numChannels, numSamples);
    }

    /** Audio thread, after the section. Publishes both. */
    void writeOutput (const float* const* data, int numChannels, int numSamples) noexcept
    {
        write (outL, outR, data, numChannels, numSamples);
        pending += numSamples;
        written.store (pending, std::memory_order_release);
    }

    /** Display: the samples written after position `from` (at most maxCount, the newest), the output
        and the input it came from. Returns the position to read from next time; count is set to the
        number copied. Input from before the start reads as silence. After a reset (`from` beyond what
        was written) it starts again with the newest samples. */
    int64_t read (int64_t from, float* inLeft, float* inRight, float* outLeft, float* outRight, int maxCount, int& count) const noexcept
    {
        const int64_t w = written.load (std::memory_order_acquire);
        const int lat = latency.load (std::memory_order_relaxed);

        if (from > w)
            from = 0;

        const int64_t start = std::max ({ from, w - (int64_t) maxCount, w - (int64_t) (capacity / 2 - lat), (int64_t) 0 });
        count = (int) std::max ((int64_t) 0, w - start);

        for (int k = 0; k < count; ++k)
        {
            const int64_t po = start + k, pin = po - lat;
            const auto o = (size_t) (po & (capacity - 1)), i = (size_t) (pin & (capacity - 1));
            outLeft[k]  = po >= 0 ? outL[o] : 0.0f;
            outRight[k] = po >= 0 ? outR[o] : 0.0f;
            inLeft[k]   = pin >= 0 ? inL[i] : 0.0f;
            inRight[k]  = pin >= 0 ? inR[i] : 0.0f;
        }

        return w;
    }

    double getSampleRate() const noexcept   { return rate.load (std::memory_order_relaxed); }

private:
    void write (std::vector<float>& left, std::vector<float>& right, const float* const* data, int numChannels, int numSamples) noexcept
    {
        const float* l = data[0];
        const float* r = data[numChannels > 1 ? 1 : 0];

        for (int i = 0; i < numSamples; ++i)
        {
            const auto k = (size_t) ((pending + i) & (capacity - 1));
            left[k] = l[i];
            right[k] = r[i];
        }
    }

    std::vector<float> inL, inR, outL, outR;
    std::atomic<int64_t> written { 0 };
    int64_t pending = 0;
    std::atomic<double> rate { 48000.0 };
    std::atomic<int> latency { 0 };
};
} // namespace slitage::dsp
