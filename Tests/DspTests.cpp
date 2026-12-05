// Objective tests for the Slitage sound engine.
//
//   SlitageDspTests [outputDir] [--quick]
//
// Every check compares a measurement with a number from a standard, a paper or the design
// (latency, level, bit rate, distortion, noise, speed deviation ...). The measurements are printed,
// so the calibration tables in the manual can be taken from this output.

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>
#include <juce_dsp/juce_dsp.h>

#include "dsp/Engine.h"

#include <chrono>
#include <cstdio>
#include <functional>
#include <numeric>

using namespace slitage;
using Vec = std::vector<float>;

namespace
{
int failures = 0;

void check (bool ok, const juce::String& what)
{
    std::printf ("  [%s] %s\n", ok ? "PASS" : "FAIL", what.toRawUTF8());

    if (! ok)
        ++failures;
}

juce::String db (double v, int decimals = 1)   { return juce::String (v, decimals) + " dB"; }

//==============================================================================
// Signals

Vec sine (int n, double fs, double f, double rmsDbfs, double phase = 0.0)
{
    Vec x ((size_t) n);
    const double a = std::sqrt (2.0) * std::pow (10.0, rmsDbfs / 20.0);

    for (int i = 0; i < n; ++i)
        x[(size_t) i] = (float) (a * std::sin (dsp::twoPi * f * i / fs + phase));

    return x;
}

Vec pinkNoise (int n, uint64_t seed, double rmsDbfs)
{
    dsp::Random r (seed);
    Vec x ((size_t) n);
    double b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0;

    for (auto& s : x)
    {
        const double w = r.bipolar();
        b0 = 0.99886 * b0 + w * 0.0555179;  b1 = 0.99332 * b1 + w * 0.0750759;
        b2 = 0.96900 * b2 + w * 0.1538520;  b3 = 0.86650 * b3 + w * 0.3104856;
        b4 = 0.55000 * b4 + w * 0.5329522;  b5 = -0.7616 * b5 - w * 0.0168980;
        s = (float) (b0 + b1 + b2 + b3 + b4 + b5 + b6 + w * 0.5362);
        b6 = w * 0.115926;
    }

    const double cur = std::sqrt (std::inner_product (x.begin(), x.end(), x.begin(), 0.0) / n);
    const double g = std::pow (10.0, rmsDbfs / 20.0) / cur;

    for (auto& s : x)
        s = (float) (s * g);

    return x;
}

Vec whiteNoise (int n, uint64_t seed, double rmsDbfs)
{
    dsp::Random r (seed);
    Vec x ((size_t) n);
    const double g = std::pow (10.0, rmsDbfs / 20.0);

    for (auto& s : x)
        s = (float) (g * r.gaussian());

    return x;
}

/** Something music-like: a harmonic tone with vibrato, a bass line and short noise hits. */
Vec musicLike (int n, double fs, uint64_t seed, double rmsDbfs)
{
    Vec x ((size_t) n);
    dsp::Random r (seed);
    double ph = 0.0, phBass = 0.0, env = 0.0;

    for (int i = 0; i < n; ++i)
    {
        const double t = i / fs;
        const double f = 330.0 * (1.0 + 0.005 * std::sin (dsp::twoPi * 5.2 * t));
        ph += f / fs;
        phBass += (t - std::floor (t) < 0.5 ? 55.0 : 73.4) / fs;
        double s = 0.0;

        for (int h = 1; h * f < 0.45 * fs; ++h)
            s += std::sin (dsp::twoPi * h * ph) / (h * std::sqrt ((double) h));

        s += 0.8 * std::sin (dsp::twoPi * phBass);

        if (i % (int) (0.25 * fs) == 0)
            env = 1.0;

        env *= std::exp (-1.0 / (0.03 * fs));
        s += 1.5 * env * r.bipolar();
        x[(size_t) i] = (float) s;
    }

    const double cur = std::sqrt (std::inner_product (x.begin(), x.end(), x.begin(), 0.0) / n);
    const double g = std::pow (10.0, rmsDbfs / 20.0) / cur;

    for (auto& s : x)
        s = (float) (s * g);

    return x;
}

//==============================================================================
// Measurements

double rmsDb (const Vec& x, int start = 0, int len = -1)
{
    if (len < 0)
        len = (int) x.size() - start;

    double s = 0.0;

    for (int i = start; i < start + len; ++i)
        s += (double) x[(size_t) i] * x[(size_t) i];

    return 10.0 * std::log10 (s / std::max (1, len) + 1e-300);
}

double peakAbs (const Vec& x, int start = 0)
{
    double p = 0.0;

    for (size_t i = (size_t) start; i < x.size(); ++i)
        p = std::max (p, (double) std::abs (x[i]));

    return p;
}

/** Amplitude of the component at f (Blackman-Harris window, any frequency). */
double toneAmp (const Vec& y, double f, double fs, int start, int len)
{
    std::complex<double> acc;
    double wsum = 0.0;

    for (int i = 0; i < len; ++i)
    {
        const double t = (double) i / (len - 1);
        const double w = 0.35875 - 0.48829 * std::cos (dsp::twoPi * t) + 0.14128 * std::cos (2 * dsp::twoPi * t) - 0.01168 * std::cos (3 * dsp::twoPi * t);
        acc += w * (double) y[(size_t) (start + i)] * std::polar (1.0, -dsp::twoPi * f * (start + i) / fs);
        wsum += w;
    }

    return 2.0 * std::abs (acc) / wsum;
}

double toneDb (const Vec& y, double f, double fs, int start, int len)
{
    return 20.0 * std::log10 (toneAmp (y, f, fs, start, len) / std::sqrt (2.0) + 1e-300);   // dBFS RMS
}

/** Total harmonic distortion (harmonics 2..10 below Nyquist) relative to the fundamental. */
double thd (const Vec& y, double f, double fs, int start, int len, double* h2 = nullptr, double* h3 = nullptr)
{
    const double a1 = toneAmp (y, f, fs, start, len);
    double sum = 0.0;

    for (int k = 2; k <= 10 && k * f < 0.48 * fs; ++k)
    {
        const double a = toneAmp (y, k * f, fs, start, len);
        sum += a * a;

        if (k == 2 && h2 != nullptr) *h2 = a / a1;
        if (k == 3 && h3 != nullptr) *h3 = a / a1;
    }

    return std::sqrt (sum) / a1;
}

/** Averaged power spectrum (Hann, 50 % overlap). */
std::vector<double> powerSpectrum (const Vec& x, int start, int len, int order = 13)
{
    const int N = 1 << order;
    juce::dsp::FFT fft (order);
    std::vector<float> buf ((size_t) (2 * N));
    std::vector<double> acc ((size_t) (N / 2 + 1), 0.0);
    int count = 0;

    for (int s = start; s + N <= start + len; s += N / 2)
    {
        std::fill (buf.begin(), buf.end(), 0.0f);

        for (int i = 0; i < N; ++i)
            buf[(size_t) i] = (float) (x[(size_t) (s + i)] * (0.5 - 0.5 * std::cos (dsp::twoPi * i / N)));

        fft.performFrequencyOnlyForwardTransform (buf.data(), true);

        for (int k = 0; k <= N / 2; ++k)
            acc[(size_t) k] += (double) buf[(size_t) k] * buf[(size_t) k];

        ++count;
    }

    for (auto& a : acc)
        a /= std::max (1, count);

    return acc;
}

/** Everything below 20 kHz that is not the 9 kHz tone, its 2nd harmonic (18 kHz) or DC, relative to the
    tone, in dB: what aliasing leaves in the audio band. */
double inharmonicDb (const Vec& y, double fs);

double bandPower (const std::vector<double>& P, double fs, double f1, double f2)
{
    const int N = ((int) P.size() - 1) * 2;
    double s = 0.0;

    for (size_t k = 0; k < P.size(); ++k)
    {
        const double f = (double) k * fs / N;

        if (f >= f1 && f < f2)
            s += P[k];
    }

    return s;
}

double inharmonicDb (const Vec& y, double fs)
{
    const auto P = powerSpectrum (y, 4096, (int) fs - 8192, 14);
    const double total = bandPower (P, fs, 8800.0, 9200.0);
    double alias = 0.0;

    for (size_t k = 0; k < P.size(); ++k)
    {
        const double f = (double) k * fs / 16384.0;
        const bool harmonic = std::abs (f - 9000.0) < 150.0 || std::abs (f - 18000.0) < 150.0 || f < 30.0;

        if (! harmonic && f < 20000.0)
            alias += P[k];
    }

    return 10.0 * std::log10 (alias / total + 1e-30);
}

void writeWav (const juce::File& file, const Vec& L, const Vec& R, double fs)
{
    file.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> os (file.createOutputStream().release());

    if (os == nullptr)
        return;

    auto writer = wav.createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (fs).withNumChannels (2).withBitsPerSample (24));

    if (writer == nullptr)
        return;

    juce::AudioBuffer<float> b (2, (int) L.size());
    b.copyFrom (0, 0, L.data(), (int) L.size());
    b.copyFrom (1, 0, R.data(), (int) R.size());
    writer->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
}

//==============================================================================
// Running the engine

struct Stereo
{
    Vec L, R;
};

using Automation = std::function<void (int, dsp::EngineParams&)>;

/** Runs the whole engine; the result is latency-compensated and as long as the input.
    block <= 0 means random block sizes (1 ... 1500). inspect is called with the engine at the end. */
Stereo runEngine (const Vec& inL, const Vec& inR, double fs, const dsp::EngineParams& p, int block = 512,
                  Automation automation = {}, int* latencyOut = nullptr, std::function<void (dsp::Engine&)> inspect = {})
{
    juce::ScopedNoDenormals noDenormals;
    dsp::Engine e;
    e.setParams (p);
    e.prepare (fs, 512, 2);
    const int lat = e.getLatencySamples();
    const int n = (int) inL.size();
    Vec l ((size_t) (n + lat), 0.0f), r ((size_t) (n + lat), 0.0f);
    std::copy (inL.begin(), inL.end(), l.begin());
    std::copy (inR.begin(), inR.end(), r.begin());
    dsp::Random blocks (77);

    for (int pos = 0; pos < n + lat;)
    {
        const int want = block > 0 ? block : 1 + (int) (blocks.uniform() * 1500.0);
        const int len = std::min (want, n + lat - pos);
        auto q = p;

        if (automation)
            automation (pos, q);

        e.setParams (q);
        float* ch[2] = { l.data() + pos, r.data() + pos };
        e.process (ch, 2, len);
        pos += len;
    }

    if (latencyOut != nullptr)
        *latencyOut = lat;

    if (inspect)
        inspect (e);

    Stereo out;
    out.L.assign (l.begin() + lat, l.end());
    out.R.assign (r.begin() + lat, r.end());
    return out;
}

dsp::EngineParams allOff()
{
    dsp::EngineParams p;
    p.tubeOn = p.tapeOn = false;
    p.codecOn = false;
    return p;
}

dsp::EngineParams tubeOnly (dsp::TubeType t, double drive, double bias = 0.0)
{
    auto p = allOff();
    p.tubeOn = true;
    p.tube.type = t;
    p.tube.driveDb = drive;
    p.tube.bias = bias;
    return p;
}

dsp::EngineParams tapeOnly (dsp::TapeSpeed s, double drive, double bias = 0.0)
{
    auto p = allOff();
    p.tapeOn = true;
    p.tape.speed = s;
    p.tape.driveDb = drive;
    p.tape.bias = bias;
    return p;
}

dsp::EngineParams codecOnly (double kbps, int block = dsp::numCodecBlocks - 1)
{
    auto p = allOff();
    p.codecOn = true;
    p.codec.bitrateKbps = kbps;
    p.codec.blockIndex = block;
    return p;
}

/** Runs one codec core directly, frame by frame, and collects the frame information. */
struct CoreRun
{
    Stereo out;   // aligned with the input
    double bitsPerSecond = 0.0, lostShare = 0.0, meanBurst = 0.0;
    int frames = 0;
};

CoreRun runCore (const Vec& inL, const Vec& inR, double fs, const dsp::CodecSettings& s, int block, bool bypass = false)
{
    dsp::CodecLayout layout;
    layout.build (dsp::codecHop (block, fs), fs);
    dsp::CodecCore core;
    core.prepare (dsp::codecMaxHop (fs), 2);
    core.configure (layout);
    core.setSettings (s, 2);
    core.bypassQuantisation = bypass;

    const int hop = layout.hop, align = 2 * hop;
    const int n = (int) inL.size();
    const int total = ((n + align) / hop + 1) * hop;
    Vec l ((size_t) total, 0.0f), r ((size_t) total, 0.0f), ol ((size_t) total), orr ((size_t) total);
    std::copy (inL.begin(), inL.end(), l.begin());
    std::copy (inR.begin(), inR.end(), r.begin());

    CoreRun res;
    double bits = 0.0;
    int lost = 0, bursts = 0;
    bool prevLost = false;

    for (int pos = 0; pos + hop <= total; pos += hop)
    {
        const float* in[2] = { l.data() + pos, r.data() + pos };
        float* out[2] = { ol.data() + pos, orr.data() + pos };
        core.process (in, out, hop, align);

        if (core.infoReady)
        {
            core.infoReady = false;
            ++res.frames;
            bits += core.lastInfo.bitsUsed;

            if (core.lastInfo.lost)
            {
                ++lost;

                if (! prevLost)
                    ++bursts;
            }

            prevLost = core.lastInfo.lost;
        }
    }

    res.out.L.assign (ol.begin() + align, ol.begin() + align + n);
    res.out.R.assign (orr.begin() + align, orr.begin() + align + n);
    res.bitsPerSecond = bits / (res.frames * hop / fs);
    res.lostShare = (double) lost / res.frames;
    res.meanBurst = bursts > 0 ? (double) lost / bursts : 0.0;
    return res;
}

double maxDiff (const Vec& a, const Vec& b, int start = 0)
{
    double m = 0.0;

    for (size_t i = (size_t) start; i < std::min (a.size(), b.size()); ++i)
        m = std::max (m, (double) std::abs (a[i] - b[i]));

    return m;
}
} // namespace

//==============================================================================
int main (int argc, char** argv)
{
    juce::File outDir = juce::File::getCurrentWorkingDirectory().getChildFile ("test-output");
    bool quick = false;

    for (int i = 1; i < argc; ++i)
    {
        const auto a = juce::String::fromUTF8 (argv[i]);

        if (a == "--quick") quick = true;
        else outDir = juce::File (a);
    }

    outDir.createDirectory();
    juce::ScopedNoDenormals noDenormals;
    const double fs = 48000.0;
    std::printf ("Slitage DSP tests  (output: %s)\n\n", outDir.getFullPathName().toRawUTF8());

    //==========================================================================
    std::printf ("1. Codec transform: MDCT + inverse with the sine window must reconstruct perfectly (Princen & Bradley 1986)\n");
    {
        const auto x = pinkNoise ((int) (0.5 * fs), 1, -12.0);
        const auto y = pinkNoise ((int) (0.5 * fs), 2, -12.0);
        double worst = -400.0;

        for (double rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
            for (int b = 0; b < dsp::numCodecBlocks; ++b)
            {
                const auto r = runCore (x, y, rate, {}, b, true);
                const double err = 20.0 * std::log10 (std::max (maxDiff (r.out.L, x), maxDiff (r.out.R, y)) + 1e-300);
                worst = std::max (worst, err);
            }

        check (worst < -110.0, "all block lengths at 44.1 - 192 kHz: worst error " + db (worst) + " re full scale (< -110 dB, float precision)");
    }

    //==========================================================================
    std::printf ("\n2. Latency: every path is aligned with the reported latency\n");
    {
        for (double rate : { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 })
        {
            const auto x = pinkNoise ((int) (0.4 * rate), 3, -20.0);
            int lat = 0;
            const auto r = runEngine (x, x, rate, allOff(), 512, {}, &lat);
            check (maxDiff (r.L, x) == 0.0, juce::String (rate / 1000.0, 1) + " kHz, all sections off: bit-exact delay of "
                                                + juce::String (lat) + " samples (" + juce::String (1000.0 * lat / rate, 1) + " ms)");
        }

        const auto x = pinkNoise ((int) (0.6 * fs), 4, -20.0);
        auto mix0 = codecOnly (64.0);
        mix0.tubeOn = mix0.tapeOn = true;
        mix0.mix = 0.0;
        check (maxDiff (runEngine (x, x, fs, mix0).L, x) == 0.0, "mix 0 %: the dry signal is bit-exact, whatever is switched on");

        // Every order of the chain: the same latency, and bit-exact with the sections off
        {
            int firstLatency = -1;
            bool same = true, exact = true;

            for (int c = 0; c < dsp::numChainOrders; ++c)
            {
                auto off = allOff();
                off.chain = c;
                int lat = 0;
                exact = exact && maxDiff (runEngine (x, x, fs, off, 512, {}, &lat).L, x) == 0.0;
                same = same && (firstLatency < 0 || lat == firstLatency);
                firstLatency = firstLatency < 0 ? lat : firstLatency;
            }

            check (same && exact, "all six orders of the chain: the same latency (" + juce::String (firstLatency)
                                      + " samples) and a bit-exact delay with the sections off");
        }

        // The processed paths: the best-matching lag of a band-limited signal must be 0
        auto lagOf = [&] (const dsp::EngineParams& p)
        {
            const auto r = runEngine (x, x, fs, p);
            int best = 0;
            double bestC = -1e300;

            for (int lag = -64; lag <= 64; ++lag)
            {
                double c = 0.0;

                for (int i = 4096; i < (int) x.size() - 4096; ++i)
                    c += (double) r.L[(size_t) i] * x[(size_t) (i - lag)];

                if (c > bestC)
                {
                    bestC = c;
                    best = lag;
                }
            }

            return best;
        };

        for (int b = 0; b < dsp::numCodecBlocks; ++b)
            check (lagOf (codecOnly (256.0, b)) == 0, "codec, block " + juce::String (dsp::codecBlockMs (b, fs), 1) + " ms: aligned (lag 0)");

        check (lagOf (tubeOnly (dsp::TubeType::t12AX7, 6.0)) == 0, "tube: aligned (lag 0)");
        check (lagOf (tubeOnly (dsp::TubeType::t6L6GC, 6.0)) == 0 && lagOf (tubeOnly (dsp::TubeType::tEL34, 6.0)) == 0,
               "power tubes (6L6GC, EL34): aligned (lag 0)");
        check (lagOf (tapeOnly (dsp::TapeSpeed::ips15, 0.0)) == 0, "tape 15 ips: aligned (lag 0)");

        bool allAligned = true;

        for (int c = 0; c < dsp::numChainOrders; ++c)
        {
            auto all = codecOnly (256.0);
            all.tubeOn = all.tapeOn = true;
            all.chain = c;
            allAligned = allAligned && lagOf (all) == 0;
        }

        check (allAligned, "all six orders with every section on: aligned (lag 0)");

        // ---- Low latency: the codec leaves the chain and the tape's wow/flutter delay is 1.5 ms
        auto lowOf = [] (dsp::EngineParams p) { p.lowLatency = true; return p; };

        for (double rate : { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 })
        {
            const auto xr = pinkNoise ((int) (0.4 * rate), 3, -20.0);
            int lat = 0;
            const auto r = runEngine (xr, xr, rate, lowOf (allOff()), 512, {}, &lat);
            const double ms = 1000.0 * lat / rate;
            check (maxDiff (r.L, xr) == 0.0 && ms < 5.0, "low latency, " + juce::String (rate / 1000.0, 1) + " kHz, all sections off: bit-exact delay of "
                                                        + juce::String (lat) + " samples (" + juce::String (ms, 2) + " ms; design < 5 ms)");
        }

        {
            auto codecSwitchedOn = lowOf (allOff());
            codecSwitchedOn.codecOn = true;
            check (maxDiff (runEngine (x, x, fs, codecSwitchedOn).L, x) == 0.0, "low latency with the codec switched on: still a bit-exact delay (the codec is out of the chain)");
        }

        check (lagOf (lowOf (tubeOnly (dsp::TubeType::t12AX7, 6.0))) == 0 && lagOf (lowOf (tapeOnly (dsp::TapeSpeed::ips15, 0.0))) == 0,
               "low latency: tube and tape aligned (lag 0)");

        {
            bool lowAligned = true, lowExact = true;

            for (int c = 0; c < dsp::numChainOrders; ++c)
            {
                auto all = lowOf (codecOnly (256.0));
                all.tubeOn = all.tapeOn = true;
                all.chain = c;
                lowAligned = lowAligned && lagOf (all) == 0;

                auto off = lowOf (allOff());
                off.chain = c;
                lowExact = lowExact && maxDiff (runEngine (x, x, fs, off).L, x) == 0.0;
            }

            check (lowAligned && lowExact, "low latency, all six orders: aligned with every section on, bit-exact with them off");
        }

        // ---- Switching the mode while a tone plays: fade out (10 ms), switch, wait until the new
        // pipeline is full, fade in (10 ms). Never a click, and the output comes back exactly aligned
        // with the new latency.
        {
            const int n = (int) (2.0 * fs), block = 256;
            const int toLow = (int) (0.5 * fs), toNormal = (int) (1.2 * fs);
            const auto t = sine (n, fs, 440.0, dsp::alignmentRmsDbfs);
            int latLow = 0, latNormal = 0;

            // The raw output (the latency changes on the way) and the latency each sample came out with
            auto run = [&] (dsp::EngineParams p, std::vector<int>& lat)
            {
                dsp::Engine e;
                e.setParams (p);
                e.prepare (fs, 512, 2);
                latLow = e.getLatencySamplesFor (true);
                latNormal = e.getLatencySamplesFor (false);
                Vec l = t, r = t;
                lat.assign ((size_t) n, 0);

                for (int pos = 0; pos < n; pos += block)
                {
                    const int len = std::min (block, n - pos);
                    p.lowLatency = pos >= toLow && pos < toNormal;
                    e.setParams (p);
                    float* ch[2] = { l.data() + pos, r.data() + pos };
                    e.process (ch, 2, len);
                    std::fill (lat.begin() + pos, lat.begin() + pos + len, e.getLatencySamples());
                }

                return l;
            };

            // Every section off: the output is the input delayed by the latency of the moment, bit for
            // bit, except while the switch is muted.
            std::vector<int> lat;
            const auto off = run (allOff(), lat);
            int firstMuted[2] = { -1, -1 }, lastMuted[2] = { -1, -1 }, outside = 0;
            bool finite = true;

            for (int i = 0; i < n; ++i)
            {
                finite = finite && std::isfinite (off[(size_t) i]);
                const int src = i - lat[(size_t) i];
                const float expected = src >= 0 ? t[(size_t) src] : 0.0f;

                if (off[(size_t) i] == expected || i < latNormal)
                    continue;

                const int w = i >= toNormal ? 1 : (i >= toLow ? 0 : -1);

                if (w < 0)
                {
                    ++outside;
                    continue;
                }

                if (firstMuted[w] < 0)
                    firstMuted[w] = i;

                lastMuted[w] = i;
            }

            const int fade = (int) std::lround (0.010 * fs);
            const double muteLowMs = 1000.0 * (lastMuted[0] + 1 - toLow) / fs, muteNormalMs = 1000.0 * (lastMuted[1] + 1 - toNormal) / fs;
            const bool lowInTime = lastMuted[0] >= 0 && lastMuted[0] < toLow + 2 * fade + latLow + 2 * block;
            const bool normalInTime = lastMuted[1] >= 0 && lastMuted[1] < toNormal + 2 * fade + latNormal + 2 * block;
            check (finite && outside == 0 && lowInTime && normalInTime,
                   "switching to low latency and back, sections off: bit-exact with the new latency after a mute of "
                       + juce::String (muteLowMs, 1) + " ms (to " + juce::String (latLow) + " samples) and "
                       + juce::String (muteNormalMs, 1) + " ms (to " + juce::String (latNormal) + " samples)");

            // Every section on: no click, and the tone comes back at the level of a fresh start in that mode
            dsp::EngineParams on;   // tube, tape and codec
            const auto y = run (on, lat);
            double steady = 0.0, during = 0.0;

            for (int i = 1; i < n; ++i)
            {
                const double d = std::abs ((double) y[(size_t) i] - y[(size_t) i - 1]);
                const bool switching = (i >= toLow && i < toLow + (int) (0.1 * fs)) || (i >= toNormal && i < toNormal + (int) (0.15 * fs));

                if (i > latNormal + (int) (0.1 * fs) && i < toLow)
                    steady = std::max (steady, d);
                else if (switching)
                    during = std::max (during, d);
            }

            check (during < 1.5 * steady, "switching with every section on: largest step between samples " + juce::String (during, 4)
                                              + " (steady tone " + juce::String (steady, 4) + "): no click");

            const int win = (int) (0.4 * fs);
            const double afterLow = toneDb (y, 440.0, fs, toLow + (int) (0.2 * fs), win);
            const double afterNormal = toneDb (y, 440.0, fs, toNormal + (int) (0.2 * fs), win);
            const double freshLow = toneDb (runEngine (t, t, fs, lowOf (on)).L, 440.0, fs, (int) (0.5 * fs), win);
            const double freshNormal = toneDb (runEngine (t, t, fs, on).L, 440.0, fs, (int) (0.5 * fs), win);
            check (std::abs (afterLow - freshLow) < 0.05 && std::abs (afterNormal - freshNormal) < 0.05,
                   "after each switch the tone is back at the level of a fresh start in that mode ("
                       + db (afterLow - freshLow, 3) + ", " + db (afterNormal - freshNormal, 3) + ")");
        }
    }

    //==========================================================================
    std::printf ("\n3. Codec rate control: the coded frames use the bit rate that was asked for\n");
    {
        const auto x = musicLike ((int) (quick ? 4 * fs : 8 * fs), fs, 5, -16.0);
        const auto xr = musicLike ((int) (quick ? 4 * fs : 8 * fs), fs, 6, -16.0);

        for (double kbps : { 32.0, 64.0, 128.0, 256.0 })
            for (int b : { 2, 4 })
            {
                dsp::CodecSettings s;
                s.bitrateKbps = kbps;
                const auto r = runCore (x, xr, fs, s, b);
                const double ratio = r.bitsPerSecond / (kbps * 1000.0);
                check (ratio > 0.93 && ratio < 1.05, juce::String (kbps, 0) + " kbit/s, block " + juce::String (dsp::codecBlockMs (b, fs), 1)
                                                         + " ms: " + juce::String (r.bitsPerSecond / 1000.0, 1) + " kbit/s used (within -7 / +5 %)");
            }
    }

    //==========================================================================
    std::printf ("\n4. Codec quality falls with the bit rate; the lowpass follows LAME's table\n");
    {
        const int n = (int) (quick ? 3 * fs : 6 * fs);
        const auto x = musicLike (n, fs, 7, -16.0);
        const auto xr = musicLike (n, fs, 8, -16.0);
        double previous = 1e9;
        bool monotonic = true;
        juce::String line;

        // Same lowpass for all rates, noise measured below it: only the quantisation is compared
        for (double kbps : { 320.0, 192.0, 128.0, 96.0, 64.0, 32.0 })
        {
            dsp::CodecSettings s;
            s.bitrateKbps = kbps;
            s.autoBandwidth = false;
            s.bandwidthHz = 16000.0;
            const auto r = runCore (x, xr, fs, s, 4);
            Vec e (x.size());

            for (size_t i = 0; i < x.size(); ++i)
                e[i] = r.out.L[i] - x[i];

            const auto Px = powerSpectrum (x, 8192, (int) x.size() - 16384);
            const auto Pe = powerSpectrum (e, 8192, (int) x.size() - 16384);
            const double snr = 10.0 * std::log10 (bandPower (Px, fs, 40.0, 15000.0) / bandPower (Pe, fs, 40.0, 15000.0));
            monotonic = monotonic && snr < previous;
            previous = snr;
            line << juce::String (kbps, 0) << ": " << juce::String (snr, 1) << " dB   ";
        }

        check (monotonic, "signal-to-noise ratio below 15 kHz falls with the bit rate (" + line.trimEnd() + ")");

        check (std::abs (dsp::autoBandwidthHz (128.0, 2) - 17000.0) < 1.0 && std::abs (dsp::autoBandwidthHz (64.0, 1) - 16500.0) < 1.0,
               "automatic lowpass: 128 kbit/s stereo -> 17.0 kHz, 64 kbit/s mono -> 16.5 kHz (LAME: optimum_bandwidth table, x 1.5 for mono)");

        const auto w = whiteNoise ((int) (2 * fs), 9, -20.0);
        dsp::CodecSettings s;
        s.bitrateKbps = 128.0;
        const auto r = runCore (w, w, fs, s, 4);
        const auto Pin = powerSpectrum (w, 8192, (int) w.size() - 8192);
        const auto Pout = powerSpectrum (r.out.L, 8192, (int) w.size() - 8192);
        const double stop = 10.0 * std::log10 (bandPower (Pout, fs, 17800.0, 23000.0) / bandPower (Pin, fs, 17800.0, 23000.0));
        const double pass = 10.0 * std::log10 (bandPower (Pout, fs, 200.0, 4000.0) / bandPower (Pin, fs, 200.0, 4000.0));
        check (stop < -60.0, "white noise at 128 kbit/s: nothing is sent above the 17 kHz lowpass (" + db (stop) + " at 17.8 - 23 kHz)");
        check (std::abs (pass) < 1.0, "... while 200 Hz - 4 kHz keeps its level (" + db (pass, 2) + ")");
    }

    //==========================================================================
    std::printf ("\n5. Joint stereo, packet loss and clock jitter\n");
    {
        const auto x = musicLike ((int) (3 * fs), fs, 10, -16.0);
        dsp::CodecSettings s;
        s.bitrateKbps = 96.0;
        const auto r = runCore (x, x, fs, s, 4);
        check (maxDiff (r.out.L, r.out.R) == 0.0, "a mono signal stays exactly mono (mid/side coding sends no side)");

        s.packetLoss = 0.2;
        const auto lossRun = runCore (x, x, fs, s, 3);
        check (std::abs (lossRun.lostShare - 0.2) < 0.03 && std::abs (lossRun.meanBurst - 2.0) < 0.4,
               "20 % packet loss: " + juce::String (100.0 * lossRun.lostShare, 1) + " % of " + juce::String (lossRun.frames)
                   + " frames lost, mean burst " + juce::String (lossRun.meanBurst, 2) + " frames (Gilbert-Elliott, mean burst 2)");

        // Jitter: timing error of a 100 Hz tone measured per 10 ms window
        const auto tone = sine ((int) (4 * fs), fs, 100.0, -18.0);
        dsp::CodecSettings j;
        j.bitrateKbps = 320.0;
        j.jitter = 1.0;
        const auto jr = runCore (tone, tone, fs, j, 4);
        const int win = 480;
        double sum = 0.0;
        int count = 0;

        for (int st = (int) fs; st + win < (int) tone.size() - (int) fs; st += win)
        {
            std::complex<double> a, b;

            for (int i = st; i < st + win; ++i)
            {
                const auto e = std::polar (1.0, -dsp::twoPi * 100.0 * i / fs);
                a += (double) tone[(size_t) i] * e;
                b += (double) jr.out.L[(size_t) i] * e;
            }

            const double dt = std::arg (b / a) / (dsp::twoPi * 100.0);
            sum += dt * dt;
            ++count;
        }

        const double jitterMs = 1000.0 * std::sqrt (sum / count);
        check (jitterMs > 0.5 && jitterMs < 2.0, "jitter 100 %: timing error " + juce::String (jitterMs, 2) + " ms RMS (design 1.5 ms per frame, averaged by the overlap)");
    }

    //==========================================================================
    std::printf ("\n6. Longer blocks smear attacks in time (pre-echo), shorter blocks cost frequency resolution\n");
    {
        const int n = (int) (2 * fs);
        Vec click ((size_t) n, 0.0f);
        dsp::Random rr (11);

        for (int k = 0; k < 4; ++k)
            for (int i = 0; i < 200; ++i)
                click[(size_t) ((k + 1) * (int) (0.4 * fs) + i)] = (float) (0.5 * rr.bipolar() * std::exp (-i / 40.0));

        double pre[dsp::numCodecBlocks] {};

        for (int b = 0; b < dsp::numCodecBlocks; ++b)
        {
            dsp::CodecSettings s;
            s.bitrateKbps = 48.0;
            const auto r = runCore (click, click, fs, s, b);
            double e = 0.0;

            for (int k = 0; k < 4; ++k)
                for (int i = (k + 1) * (int) (0.4 * fs) - 960; i < (k + 1) * (int) (0.4 * fs) - 160; ++i)
                    e += (double) r.out.L[(size_t) i] * r.out.L[(size_t) i];

            pre[b] = 10.0 * std::log10 (e / (4 * 800) + 1e-30);
        }

        juce::String line;

        for (int b = 0; b < dsp::numCodecBlocks; ++b)
            line << juce::String (dsp::codecBlockMs (b, fs), 1) << " ms: " << (pre[b] < -250.0 ? juce::String ("silent") : db (pre[b])) << "   ";

        std::printf ("    noise 20 ... 3.3 ms before a click (dBFS):  %s\n", line.toRawUTF8());
        check (pre[4] > pre[0] + 20.0 && pre[4] > pre[2], "pre-echo grows with the block length (" + db (pre[0]) + " at 1.3 ms vs " + db (pre[4]) + " at 21 ms)");
    }

    //==========================================================================
    std::printf ("\n7. Codec stage: block length changes and 'listen to what is removed'\n");
    {
        const auto x = sine ((int) (3 * fs), fs, 440.0, -18.0);
        const auto steady = runEngine (x, x, fs, codecOnly (128.0, 4));
        auto switching = [&] (int pos, dsp::EngineParams& p) { p.codec.blockIndex = (pos / (int) (0.2 * fs)) % dsp::numCodecBlocks; };
        const auto sw = runEngine (x, x, fs, codecOnly (128.0, 4), 256, switching);

        auto maxStep = [] (const Vec& y)
        {
            double m = 0.0;

            for (size_t i = 1; i < y.size(); ++i)
                m = std::max (m, (double) std::abs (y[i] - y[i - 1]));

            return m;
        };

        const double a = maxStep (steady.L), b = maxStep (sw.L);
        check (b < 1.2 * a, "switching the block length every 200 ms: largest step " + juce::String (b, 4) + " vs " + juce::String (a, 4) + " steady (no clicks)");

        const auto m = musicLike ((int) (2 * fs), fs, 12, -16.0);
        auto removed = codecOnly (64.0, 4);
        removed.codec.listenRemoved = true;
        const auto coded = runEngine (m, m, fs, codecOnly (64.0, 4));
        const auto rem = runEngine (m, m, fs, removed);
        Vec sum (m.size());

        for (size_t i = 0; i < m.size(); ++i)
            sum[i] = coded.L[i] + rem.L[i];

        check (20.0 * std::log10 (maxDiff (sum, m) + 1e-30) < -100.0, "decoded + removed = the original (to float precision)");
        check (rmsDb (rem.L) < rmsDb (m) - 6.0, "at 64 kbit/s the removed part is " + db (rmsDb (rem.L) - rmsDb (m)) + " below the music");
    }

    //==========================================================================
    std::printf ("\n8. Tube (the preamp triodes): level compensation, harmonics and aliasing\n");
    {
        const int n = (int) fs;
        const auto tone = sine (n, fs, 1000.0, dsp::alignmentRmsDbfs);
        const char* names[] = { "12AX7", "12AT7", "12AU7" };
        double worstLevel = 0.0;
        bool rising = true, evenFirst = true;

        for (int t = 0; t < dsp::numTriodeTypes; ++t)
        {
            juce::String line;
            double previous = -1.0;

            for (double drive : { 0.0, 6.0, 12.0, 18.0, 24.0, 30.0 })
            {
                const auto r = runEngine (tone, tone, fs, tubeOnly ((dsp::TubeType) t, drive));
                double h2 = 0, h3 = 0;
                const double d = thd (r.L, 1000.0, fs, n / 2, n / 2 - 1, &h2, &h3);
                const double levelError = rmsDb (r.L, n / 2, n / 2 - 1) - dsp::alignmentRmsDbfs;   // total level, harmonics included
                worstLevel = std::max (worstLevel, std::abs (levelError));
                rising = rising && d > previous;
                previous = d;

                if (drive <= 12.0)
                    evenFirst = evenFirst && h2 > h3;

                line << juce::String (drive, 0) << " dB: " << juce::String (100.0 * d, 2) << " % (" << juce::String (levelError, 2) << ")  ";
            }

            std::printf ("    %s THD (level error dB)  %s\n", names[t], line.toRawUTF8());
        }

        check (worstLevel < 0.25, "the alignment tone keeps its total level at every drive and tube type (worst " + db (worstLevel, 2) + ")");
        check (rising, "distortion rises with the drive for all three tubes");
        check (evenFirst, "up to +12 dB drive the 2nd harmonic is stronger than the 3rd (single-ended triode)");

        const auto hot = runEngine (tone, tone, fs, tubeOnly (dsp::TubeType::t12AX7, 18.0, 1.0));
        const auto cold = runEngine (tone, tone, fs, tubeOnly (dsp::TubeType::t12AX7, 18.0, -1.0));
        const auto mid = runEngine (tone, tone, fs, tubeOnly (dsp::TubeType::t12AX7, 18.0, 0.0));
        const double dh = thd (hot.L, 1000.0, fs, n / 2, n / 2 - 1), dc = thd (cold.L, 1000.0, fs, n / 2, n / 2 - 1), dm = thd (mid.L, 1000.0, fs, n / 2, n / 2 - 1);
        check (dc > dm, "cold bias (towards cut-off) distorts more than nominal: " + juce::String (100 * dc, 2) + " % vs " + juce::String (100 * dm, 2) + " % (hot: "
                            + juce::String (100 * dh, 2) + " %)");

        // Aliasing: a 9 kHz tone hard into the tube. Only 9 and 18 kHz may come out below 24 kHz.
        const auto hf = sine ((int) fs, fs, 9000.0, -12.0);
        const double aliasDb = inharmonicDb (runEngine (hf, hf, fs, tubeOnly (dsp::TubeType::t12AX7, 24.0)).L, fs);
        check (aliasDb < -70.0, "9 kHz at +24 dB drive: everything that is not a harmonic is " + db (aliasDb) + " re the fundamental (< -70 dB)");

        const auto silence = Vec ((size_t) n, 0.0f);
        auto all = tubeOnly (dsp::TubeType::t12AX7, 24.0);
        all.tapeOn = true;
        all.codecOn = true;
        check (peakAbs (runEngine (silence, silence, fs, all).L) < 1.0e-6, "silence in, silence out (tube, tape and codec on, no hiss)");
    }

    //==========================================================================
    std::printf ("\n9. Tape: reproduce response, maximum output level, bias and hiss\n");
    {
        const int n = (int) fs;
        const char* speedNames[] = { "1 7/8", "3 3/4", "7 1/2", "15", "30" };

        for (int sp : { 2, 3, 4 })
        {
            double worst = 0.0;
            juce::String line;

            for (double f : { 40.0, 63.0, 100.0, 250.0, 1000.0, 4000.0, 8000.0, 12500.0, 16000.0, 20000.0 })
            {
                const auto t = sine (n, fs, f, -36.0);
                const auto r = runEngine (t, t, fs, tapeOnly ((dsp::TapeSpeed) sp, 0.0));
                const double measured = toneDb (r.L, f, fs, n / 2, n / 2 - 1) + 36.0;
                const double expected = dsp::TapeStage::reproduceResponseDb ((dsp::TapeSpeed) sp, 0.0, f);
                worst = std::max (worst, std::abs (measured - expected));
                line << juce::String (f >= 1000.0 ? f / 1000.0 : f, f >= 1000.0 ? 1 : 0) << (f >= 1000.0 ? "k" : "") << ": " << juce::String (measured, 1) << "  ";
            }

            std::printf ("    %s ips  %s\n", speedNames[sp], line.toRawUTF8());
            check (worst < 1.0, juce::String (speedNames[sp]) + " ips at -18 dB re alignment: response within " + db (worst, 2) + " of the design curve (< 1 dB)");
        }

        // MOL: the level where the 1 kHz tone reaches 3 % THD
        auto molOf = [&] (dsp::TapeSpeed sp, double bias)
        {
            double previousDrive = -12.0, previousThd = 0.0;

            for (double level = -12.0; level <= 24.0; level += 1.0)
            {
                const auto t = sine (n / 2, fs, 1000.0, dsp::alignmentRmsDbfs);
                const auto r = runEngine (t, t, fs, tapeOnly (sp, level, bias));
                const double d = thd (r.L, 1000.0, fs, n / 4, n / 4 - 1);

                if (d >= 0.03)
                {
                    const double frac = (0.03 - previousThd) / std::max (1e-9, d - previousThd);
                    return previousDrive + frac * (level - previousDrive);
                }

                previousDrive = level;
                previousThd = d;
            }

            return 99.0;
        };

        const double mol = molOf (dsp::TapeSpeed::ips15, 0.0);
        check (mol > 6.0 && mol < 12.0, "15 ips, nominal bias: 3 % THD at " + juce::String (mol, 1) + " dB above the alignment level (MOL of professional tape: +6 ... +12 dB)");

        const auto t6 = sine (n, fs, 1000.0, dsp::alignmentRmsDbfs + 6.0);
        double d[3];
        const double biases[3] = { -1.0, 0.0, 1.0 };

        for (int i = 0; i < 3; ++i)
            d[i] = thd (runEngine (t6, t6, fs, tapeOnly (dsp::TapeSpeed::ips15, 0.0, biases[i])).L, 1000.0, fs, n / 2, n / 2 - 1);

        check (d[0] > d[1] && d[1] > d[2], "+6 dB: under-bias distorts most, over-bias least (" + juce::String (100 * d[0], 2) + " / " + juce::String (100 * d[1], 2) + " / "
                                               + juce::String (100 * d[2], 2) + " %)");

        const double tiltOver = dsp::TapeStage::reproduceResponseDb (dsp::TapeSpeed::ips15, 1.0, 10000.0);
        const double tiltUnder = dsp::TapeStage::reproduceResponseDb (dsp::TapeSpeed::ips15, -1.0, 10000.0);
        check (tiltOver < -2.0 && tiltUnder > 0.5, "10 kHz: over-bias " + db (tiltOver) + ", under-bias " + db (tiltUnder) + " (over-biasing erases short wavelengths)");

        const auto silence = Vec ((size_t) (2 * fs), 0.0f);
        auto hiss = tapeOnly (dsp::TapeSpeed::ips15, 0.0);
        hiss.tape.hissDb = -60.0;
        const double h0 = rmsDb (runEngine (silence, silence, fs, hiss).L, (int) fs / 2);
        hiss.tape.driveDb = 6.0;
        const double h6 = rmsDb (runEngine (silence, silence, fs, hiss).L, (int) fs / 2);
        check (std::abs (h0 + 60.0) < 1.0, "hiss set to -60 dBFS measures " + db (h0, 2));
        check (h6 < h0 - 3.0, "recording 6 dB hotter lowers the hiss relative to the music: " + db (h6, 2));

        // Wow & flutter: speed deviation of a 3150 Hz tone (the IEC 60386 test frequency), and how far
        // the delay was moved (the largest offset, its design bound and what the delay can hold)
        struct Transport { double deviation = 0.0, wowApplied = 0.0, peakOffset = 0.0, bound = 0.0, room = 0.0; };

        auto transport = [&] (double wow, double flutter, bool low)
        {
            const auto t = sine ((int) (12 * fs), fs, 3150.0, -24.0);
            auto p = tapeOnly (dsp::TapeSpeed::ips15, -6.0);
            p.tape.wow = wow;
            p.tape.flutter = flutter;
            p.lowLatency = low;
            Transport res;
            const auto r = runEngine (t, t, fs, p, 512, {}, nullptr, [&res] (dsp::Engine& e)
            {
                auto& st = e.tape.stage;
                res.wowApplied = st.getWowDeviation();
                res.peakOffset = st.takePeakOffset();
                res.bound = dsp::WowFlutter::wowSpan() * st.getWowDeviation() + dsp::WowFlutter::flutterSpan() * st.getFlutterDeviation();
                res.room = (st.getDelaySamples() - 4) / st.getSampleRate();
            });
            std::vector<double> zc;

            // From 1 s (settled) to 50 ms before the end: where the transport runs ahead, the last
            // milliseconds of the output read past the end of the tone.
            for (size_t i = (size_t) fs; i + 1 < r.L.size() - (size_t) (0.05 * fs); ++i)
                if (r.L[i] <= 0.0f && r.L[i + 1] > 0.0f)
                    zc.push_back ((double) i + r.L[i] / (double) (r.L[i] - r.L[i + 1]));

            double worst = 0.0;
            const int W = 8;

            for (size_t k = 0; k + W < zc.size(); ++k)
                worst = std::max (worst, std::abs (W * fs / (zc[k + W] - zc[k]) / 3150.0 - 1.0));

            res.deviation = worst;
            return res;
        };

        const double still = transport (0.0, 0.0, false).deviation;
        const auto small = transport (0.2, 0.0, false);
        const double wow = small.deviation;
        const double target = dsp::TapeTuning::maxWow * 0.04;
        check (still < 1.0e-4, "no wow or flutter: speed constant to " + juce::String (100 * still, 4) + " %");
        check (wow > 0.5 * target && wow < 1.25 * target, "wow 20 %: peak speed deviation " + juce::String (100 * wow, 3) + " % (design " + juce::String (100 * target, 3) + " %)");

        const auto full = transport (1.0, 1.0, false);
        check (full.bound < full.room && full.peakOffset <= full.bound, "wow and flutter 100 %: the delay moves at most " + juce::String (1000 * full.bound, 2)
                                                                              + " ms (reached " + juce::String (1000 * full.peakOffset, 2) + " ms) of the "
                                                                              + juce::String (1000 * full.room, 2) + " ms it holds");

        // Low latency: a 1.5 ms delay. The wow is limited softly to what it can hold; below the knee
        // (70 % of the limit) it is untouched.
        const auto lowSmall = transport (0.2, 0.0, true);
        check (std::equal_to<double>() (lowSmall.wowApplied, small.wowApplied) && std::abs (lowSmall.deviation - wow) < 0.05 * wow,
               "low latency, wow 20 %: unchanged (" + juce::String (100 * lowSmall.deviation, 3) + " % peak speed deviation)");

        const auto lowWow = transport (1.0, 0.0, true);
        const auto lowFull = transport (1.0, 1.0, true);
        check (lowWow.deviation < 0.006 && lowFull.bound < lowFull.room && lowFull.peakOffset <= lowFull.bound,
               "low latency, wow 100 %: limited to " + juce::String (100 * lowWow.wowApplied, 2) + " % (measured " + juce::String (100 * lowWow.deviation, 2)
                   + " % peak); with flutter 100 % the delay moves at most " + juce::String (1000 * lowFull.bound, 3) + " ms (reached "
                   + juce::String (1000 * lowFull.peakOffset, 3) + " ms) of the " + juce::String (1000 * lowFull.room, 3) + " ms it holds");
    }

    //==========================================================================
    std::printf ("\n10. Robustness and repeatability\n");
    {
        const auto x = musicLike ((int) (2 * fs), fs, 13, -14.0);
        dsp::EngineParams p;
        p.tube.driveDb = 12.0;
        p.tape.wow = 0.3;
        p.tape.flutter = 0.3;
        p.tape.hissDb = -70.0;
        p.codec.bitrateKbps = 64.0;
        p.codec.jitter = 0.5;
        p.codec.packetLoss = 0.1;
        p.emphasis.lowDb = 4.0;
        p.emphasis.highDb = -3.0;
        const auto fixed = runEngine (x, x, fs, p, 512);
        const auto random = runEngine (x, x, fs, p, 0);
        check (maxDiff (fixed.L, random.L) == 0.0 && maxDiff (fixed.R, random.R) == 0.0, "random block sizes (1 - 1500) give exactly the same output as blocks of 512 (emphasis on)");

        auto wild = [] (int pos, dsp::EngineParams& q)
        {
            const int step = pos / 2400;
            q.tube.type = (dsp::TubeType) (step % dsp::numTubeTypes);
            q.tape.speed = (dsp::TapeSpeed) ((step / 2) % 5);
            q.chain = (step / 3) % dsp::numChainOrders;
            q.codec.blockIndex = step % 5;
            q.tubeOn = (step % 7) != 0;
            q.codecOn = (step % 11) != 0;
            q.tube.driveDb = (step * 7) % 36;
            q.tape.bias = ((step * 3) % 21) / 10.0 - 1.0;
            q.emphasis.lowDb = (step * 5) % 25 - 12.0;
            q.emphasis.highDb = 12.0 - (step * 7) % 25;
            q.emphasis.lowHz = 30.0 + (step * 37) % 470;
            q.emphasis.highHz = 1000.0 + (step * 1300) % 11000;
        };

        const auto big = sine ((int) (3 * fs), fs, 60.0, 6.0);   // +9 dBFS peak
        const auto r = runEngine (big, big, fs, p, 333, wild);
        bool finite = true;

        for (auto v : r.L)
            finite = finite && std::isfinite (v);

        check (finite && peakAbs (r.L) < 16.0, "parameters changed every 50 ms with a +9 dBFS input: output finite, peak " + juce::String (peakAbs (r.L), 2));

        Vec bad = x;
        bad[1000] = std::numeric_limits<float>::quiet_NaN();
        bad[2000] = std::numeric_limits<float>::infinity();
        const auto rb = runEngine (bad, bad, fs, p);
        bool fin = true;

        for (auto v : rb.L)
            fin = fin && std::isfinite (v);

        check (fin, "NaN and infinity in the input are removed before they reach any filter");
    }

    //==========================================================================
    std::printf ("\n11. Changing the order, the VU meter, the oscilloscope and the goniometer\n");
    {
        // A new order while a tone plays: a crossfade through the aligned original, never a click
        {
            const auto t = sine ((int) (1.5 * fs), fs, 440.0, dsp::alignmentRmsDbfs);
            const dsp::EngineParams p;   // all three sections on
            const auto r = runEngine (t, t, fs, p, 256, [] (int pos, dsp::EngineParams& q) { q.chain = pos < 24000 ? 0 : (pos < 48000 ? 4 : 3); });
            double steady = 0.0, during = 0.0;

            for (size_t i = 1; i < r.L.size(); ++i)
            {
                const double d = std::abs ((double) r.L[i] - r.L[i - 1]);
                (i < 20000 ? steady : during) = std::max (i < 20000 ? steady : during, d);
            }

            check (during < 1.5 * steady, "two order changes while a tone plays: largest step between samples " + juce::String (during, 4)
                                              + " (steady tone " + juce::String (steady, 4) + "): no click");
        }

        // VU needle (IEC 60268-17): a sine at the reference level, applied suddenly. 997 Hz rather than
        // 1 kHz, so the samples fall on every phase of the tone (at 48 kHz, the 48 samples of a 1 kHz
        // period average |sin| 0.012 dB low, which is the sampling and not the meter).
        auto stepTest = [&] (double frameSeconds, double& t99, double& peak, double& last)
        {
            const auto tone = sine ((int) (2 * fs), fs, 997.0, 0.0);   // RMS 1
            const int frame = std::max (1, (int) std::lround (frameSeconds * fs));
            dsp::VuBallistics needle;
            t99 = -1.0;
            peak = 0.0;

            for (int i = 0; i + frame <= (int) tone.size(); i += frame)
            {
                double u = 0.0;

                for (int k = 0; k < frame; ++k)
                    u += std::abs ((double) tone[(size_t) (i + k)]) * dsp::pi / (2.0 * std::sqrt (2.0));

                needle.advance (u / frame, frame / fs);

                if (t99 < 0.0 && needle.deflection() >= 0.99)
                    t99 = (i + frame) / fs;

                peak = std::max (peak, needle.deflection());
            }

            last = needle.deflection();
        };

        double t99, peak, last;
        stepTest (1.0 / fs, t99, peak, last);
        std::printf ("    needle: damping %.4f, natural frequency %.3f Hz\n", dsp::VuBallistics::damping(), dsp::VuBallistics::naturalFrequency() / dsp::twoPi);
        check (t99 > 0.27 && t99 < 0.33, "VU needle reaches 99 % of the deflection after " + juce::String (1000.0 * t99, 1) + " ms (IEC 60268-17: 300 ms +- 10 %)");
        check (peak - 1.0 >= 0.01 && peak - 1.0 <= 0.015, "overshoot " + juce::String (100.0 * (peak - 1.0), 2) + " % (IEC 60268-17: 1 ... 1.5 %)");
        check (std::abs (dsp::VuBallistics::toVu (last)) < 0.01, "a sine at the reference level reads " + juce::String (dsp::VuBallistics::toVu (last), 3) + " VU");
        stepTest (1.0 / 60.0, t99, peak, last);
        check (t99 > 0.27 && t99 < 0.335, "moved by the display at 60 frames per second: 99 % after " + juce::String (1000.0 * t99, 1) + " ms");

        // The tube's meter, through the engine
        auto vuOf = [&] (const dsp::EngineParams& p)
        {
            const auto t = sine ((int) fs, fs, 997.0, dsp::alignmentRmsDbfs);
            Vec l = t, r = t;
            dsp::Engine e;
            e.setParams (p);
            e.prepare (fs, 512, 2);

            for (int pos = 0; pos < (int) l.size(); pos += 512)
            {
                float* ch[2] = { l.data() + pos, r.data() + pos };
                e.process (ch, 2, std::min (512, (int) l.size() - pos));
            }

            std::array<double, 2> mean {};
            e.tube.vu.take (mean);
            return dsp::VuBallistics::toVu (mean[0]);
        };

        const double tube6 = vuOf (tubeOnly (dsp::TubeType::t12AX7, 6.0)), tube21 = vuOf (tubeOnly (dsp::TubeType::t12AX7, 21.0));
        check (std::abs (tube6 + 15.0) < 0.05 && std::abs (tube21) < 0.05,
               "tube VU (grid level): the 0 VU tone reads " + juce::String (tube6, 2) + " VU at +6 dB drive and " + juce::String (tube21, 2)
                   + " VU at +21 dB, where its peaks reach the grid-current point");
        // The best lag between a display's output and input (within +-32 samples), and their correlation there
        auto lagAndCorrelation = [] (const Vec& in, const Vec& out, int& best, double& correlation)
        {
            const int n = (int) in.size();
            double bestC = -1e300;
            best = 0;

            for (int lag = -32; lag <= 32; ++lag)
            {
                double c = 0.0;

                for (int i = 64; i < n - 64; ++i)
                    c += (double) out[(size_t) i] * in[(size_t) (i - lag)];

                if (c > bestC)
                {
                    bestC = c;
                    best = lag;
                }
            }

            double io = 0.0, ii = 0.0, oo = 0.0;

            for (int i = 64; i < n - 64; ++i)
            {
                io += (double) out[(size_t) i] * in[(size_t) i];
                ii += (double) in[(size_t) i] * in[(size_t) i];
                oo += (double) out[(size_t) i] * out[(size_t) i];
            }

            correlation = io / std::sqrt (std::max (1e-30, ii * oo));
        };

        // Oscilloscope: the tape's output lines up with the input it came from (the tape's delay, its
        // oversampling and the middle of its wow and flutter, taken out)
        {
            // startLow: prepared in low latency; switchAt: the sample where low latency is switched on
            auto scope = [&] (bool startLow, int switchAt, const juce::String& what)
            {
                const auto m = musicLike ((int) fs, fs, 21, -16.0);
                Vec l = m, r = m;
                dsp::Engine e;
                auto p = tapeOnly (dsp::TapeSpeed::ips15, 0.0);
                p.lowLatency = startLow;
                e.setParams (p);
                e.prepare (fs, 512, 2);

                for (int pos = 0; pos < (int) l.size(); pos += 512)
                {
                    p.lowLatency = startLow || (switchAt >= 0 && pos >= switchAt);
                    e.setParams (p);
                    float* ch[2] = { l.data() + pos, r.data() + pos };
                    e.process (ch, 2, std::min (512, (int) l.size() - pos));
                }

                constexpr int n = 8192;
                Vec in ((size_t) n), out ((size_t) n);
                e.tapeScope.read (in.data(), out.data(), n);
                int best = 0;
                double correlation = 0.0;
                lagAndCorrelation (in, out, best, correlation);
                check (best == 0 && correlation > 0.9, "oscilloscope" + what + ": the tape's output lines up with its input (lag " + juce::String (best)
                                                           + ", correlation " + juce::String (correlation, 3) + " at 15 ips, drive 0 dB)");
            };

            scope (false, -1, {});
            scope (true, -1, " in low latency");
            scope (false, (int) (0.3 * fs), " after switching to low latency");
        }

        // Goniometer: both channels of the codec's output line up with the input they came from
        auto gonio = [&] (const Vec& left, const Vec& right, double kbps, bool joint, Vec& inL, Vec& inR, Vec& outL, Vec& outR,
                          bool removed = false)
        {
            Vec l = left, r = right;
            auto p = codecOnly (kbps);
            p.codec.jointStereo = joint;
            p.codec.listenRemoved = removed;
            dsp::Engine e;
            e.setParams (p);
            e.prepare (fs, 512, 2);

            for (int pos = 0; pos < (int) l.size(); pos += 512)
            {
                float* ch[2] = { l.data() + pos, r.data() + pos };
                e.process (ch, 2, std::min (512, (int) l.size() - pos));
            }

            const int n = (int) (fs * 0.5);
            for (auto* v : { &inL, &inR, &outL, &outR })
                v->assign ((size_t) n, 0.0f);

            int count = 0;
            e.codecGonio.read (-1, inL.data(), inR.data(), outL.data(), outR.data(), n, count);
            return count;
        };

        const auto musicL = musicLike ((int) (2 * fs), fs, 31, -16.0), musicR0 = musicLike ((int) (2 * fs), fs, 32, -16.0);
        Vec musicR (musicL.size());

        for (size_t i = 0; i < musicR.size(); ++i)
            musicR[i] = 0.7f * musicL[i] + 0.3f * musicR0[i];   // stereo with a common middle, like a mix

        {
            Vec inL, inR, outL, outR;
            const int count = gonio (musicL, musicR, 320.0, true, inL, inR, outL, outR);
            int bestL = 0, bestR = 0;
            double cl = 0.0, cr = 0.0;
            lagAndCorrelation (inL, outL, bestL, cl);
            lagAndCorrelation (inR, outR, bestR, cr);
            check (count == (int) inL.size() && bestL == 0 && bestR == 0 && cl > 0.9 && cr > 0.9,
                   "goniometer: both channels of the codec's output line up with their input (lag " + juce::String (bestL) + " and "
                       + juce::String (bestR) + ", correlation " + juce::String (cl, 3) + " and " + juce::String (cr, 3) + " at 320 kbit/s)");
        }

        // What the goniometer shows: the side (L - R) against the middle (L + R), before and after the codec
        auto sideToMidDb = [] (const Vec& l, const Vec& r)
        {
            double mid = 0.0, side = 0.0;

            for (size_t i = 0; i < l.size(); ++i)
            {
                mid += std::pow ((double) l[i] + r[i], 2.0);
                side += std::pow ((double) l[i] - r[i], 2.0);
            }

            return side > 0.0 ? 10.0 * std::log10 (side / std::max (1e-30, mid)) : -300.0;
        };

        {
            // A mono signal: the side is coded as nothing and the figure stays a line
            Vec inL, inR, outL, outR;
            gonio (musicL, musicL, 64.0, true, inL, inR, outL, outR);
            const double joint = sideToMidDb (outL, outR);
            gonio (musicL, musicL, 64.0, false, inL, inR, outL, outR);
            const double separate = sideToMidDb (outL, outR);
            check (joint < -200.0 && separate < -200.0,
                   "goniometer, mono in at 64 kbit/s: the output has no side at all, with joint stereo and without (an upright line)");
        }

        {
            // Stereo: how wide the figure is before and after the codec, at a few bitrates. A narrow mix
            // (most of it in the middle) and a wide one.
            Vec inL, inR, outL, outR;

            for (const double share : { 0.3, 0.7 })
            {
                Vec right (musicL.size());

                for (size_t i = 0; i < right.size(); ++i)
                    right[i] = (float) ((1.0 - share) * musicL[i] + share * musicR0[i]);

                for (const bool joint : { true, false })
                {
                    juce::String line;

                    for (double kbps : { 320.0, 128.0, 64.0, 32.0, 16.0 })
                    {
                        gonio (musicL, right, kbps, joint, inL, inR, outL, outR);
                        line << juce::String (kbps, 0) << ": " << db (sideToMidDb (outL, outR) - sideToMidDb (inL, inR)) << "   ";
                    }

                    std::printf ("    side relative to the middle %s in; change through the codec, %s: %s\n",
                                 db (sideToMidDb (inL, inR)).toRawUTF8(), joint ? "joint stereo" : "left/right  ", line.toRawUTF8());
                }
            }
        }

        {
            // What the codec removes differs more between the channels than the music does
            Vec inL, inR, outL, outR;
            gonio (musicL, musicR, 64.0, true, inL, inR, outL, outR, true);
            const double removedSide = sideToMidDb (outL, outR), musicSide = sideToMidDb (inL, inR);
            check (removedSide > musicSide + 6.0, "goniometer, LISTEN on REMOVED at 64 kbit/s: what is removed is wider than the music (side "
                                                      + db (removedSide) + " relative to its middle, the music's " + db (musicSide) + ")");
        }
    }

    //==========================================================================
    std::printf ("\n12. Calibration, emphasis and the power stage\n");
    {
        const int n = (int) fs;
        auto calibrated = [] (dsp::EngineParams p, double dbfs) { p.calibrationDbfs = dbfs; return p; };

        // Calibration: a tone at the calibrated 0 VU level behaves exactly as the alignment tone does at
        // -18 dBFS: the same distortion, the same level relative to its input, the same VU reading.
        {
            double worstThd = 0.0, worstLevel = 0.0;
            juce::String line;
            const std::pair<const char*, dsp::EngineParams> cases[] = { { "tube 12AX7 +18 dB", tubeOnly (dsp::TubeType::t12AX7, 18.0) },
                                                                        { "tape 15 ips +8 dB", tapeOnly (dsp::TapeSpeed::ips15, 8.0) } };

            for (const auto& [name, base] : cases)
            {
                const auto ref = sine (n, fs, 1000.0, dsp::alignmentRmsDbfs);
                const auto r0 = runEngine (ref, ref, fs, base);
                const double thd0 = thd (r0.L, 1000.0, fs, n / 2, n / 2 - 1);
                const double level0 = rmsDb (r0.L, n / 2, n / 2 - 1) - dsp::alignmentRmsDbfs;

                for (double cal : { -24.0, -20.0, -14.0, -8.0 })
                {
                    const auto t = sine (n, fs, 1000.0, cal);
                    const auto r = runEngine (t, t, fs, calibrated (base, cal));
                    const double d = thd (r.L, 1000.0, fs, n / 2, n / 2 - 1);
                    worstThd = std::max (worstThd, std::abs (dsp::gainToDb (d / thd0)));
                    worstLevel = std::max (worstLevel, std::abs (rmsDb (r.L, n / 2, n / 2 - 1) - cal - level0));
                }

                line << name << ": " << juce::String (100.0 * thd0, 2) << " % THD   ";
            }

            std::printf ("    0 VU tone, at -18 dBFS and at the calibrated level  %s\n", line.toRawUTF8());
            check (worstThd < 0.01 && worstLevel < 0.01,
                   "calibration -24 to -8 dBFS: the tone at 0 VU distorts as at -18 dBFS (THD within " + db (worstThd, 3)
                       + ") and keeps its level (within " + db (worstLevel, 3) + ")");

            // The VU meter reads the grid, so it follows the calibration
            auto vuAt = [&] (double cal)
            {
                const auto t = sine (n, fs, 997.0, cal);
                Vec l = t, r = t;
                dsp::Engine e;
                e.setParams (calibrated (tubeOnly (dsp::TubeType::t12AX7, 21.0), cal));
                e.prepare (fs, 512, 2);

                for (int pos = 0; pos < (int) l.size(); pos += 512)
                {
                    float* ch[2] = { l.data() + pos, r.data() + pos };
                    e.process (ch, 2, std::min (512, (int) l.size() - pos));
                }

                std::array<double, 2> mean {};
                e.tube.vu.take (mean);
                return dsp::VuBallistics::toVu (mean[0]);
            };

            const double vu18 = vuAt (-18.0), vu14 = vuAt (-14.0);
            check (std::abs (vu18) < 0.05 && std::abs (vu14) < 0.05,
                   "VU at +21 dB drive: 0 VU tone reads " + juce::String (vu18, 2) + " VU at -18 dBFS and " + juce::String (vu14, 2)
                       + " VU at -14 dBFS calibrated to -14");

            // The hiss is given in dBFS and stays there
            auto hissAt = [&] (double cal)
            {
                auto p = calibrated (tapeOnly (dsp::TapeSpeed::ips15, 0.0), cal);
                p.tape.hissDb = -60.0;
                const auto silence = Vec ((size_t) n, 0.0f);
                return rmsDb (runEngine (silence, silence, fs, p).L, n / 2, n / 2 - 1);
            };

            const double hiss18 = hissAt (-18.0), hiss10 = hissAt (-10.0);
            check (std::abs (hiss18 - hiss10) < 0.1,
                   "hiss -60 dBFS: " + db (hiss18, 2) + "FS at -18 calibration, " + db (hiss10, 2) + "FS at -10 (it stays in dBFS)");
        }

        // Emphasis: shelves before the stage, their exact inverse after it
        {
            auto emphasised = [] (dsp::EngineParams p, double lowDb, double lowHz, double highDb, double highHz)
            {
                p.emphasis.lowDb = lowDb;
                p.emphasis.lowHz = lowHz;
                p.emphasis.highDb = highDb;
                p.emphasis.highHz = highHz;
                return p;
            };

            // The pre-emphasis's shape: unity at 1 kHz, the shelves where they are set
            {
                dsp::EmphasisSettings s;
                s.lowDb = 12.0;
                s.lowHz = 120.0;
                s.highDb = 12.0;
                s.highHz = 4000.0;
                const double g1k = dsp::Emphasis::gainDb (fs, s, 1000.0), g20 = dsp::Emphasis::gainDb (fs, s, 20.0),
                             g120 = dsp::Emphasis::gainDb (fs, s, 120.0), g16k = dsp::Emphasis::gainDb (fs, s, 16000.0);
                std::printf ("    LOW +12 dB at 120 Hz, HIGH +12 dB at 4 kHz: %+.2f dB at 20 Hz, %+.2f at 120 Hz, %+.2f at 1 kHz, %+.2f at 16 kHz\n",
                             g20, g120, g1k, g16k);
                check (std::abs (g1k) < 1.0e-9 && g20 > 10.0 && g16k > 10.0,
                       "the pre-emphasis is unity at 1 kHz and lifts the shelves by about 12 dB");
            }

            // The pair around a stage that only delays: an exact inverse, also while all four controls move
            {
                const int total = 3 * n, delaySamples = 541;
                const auto x = pinkNoise (total, 3, -20.0);
                dsp::Emphasis e;
                e.prepare (fs, delaySamples, 512);
                e.setDelay (delaySamples);
                Vec line ((size_t) delaySamples, 0.0f), out ((size_t) total, 0.0f);
                int w = 0;
                bool becameActive = false;

                auto through = [&] (const Vec& in, int pos, int len, Vec& dest)
                {
                    Vec buf (in.begin() + pos, in.begin() + pos + len);
                    float* ch[1] = { buf.data() };
                    e.pre (ch, 1, len);
                    becameActive = becameActive || e.isActive();

                    for (auto& v : buf)
                    {
                        std::swap (v, line[(size_t) w]);
                        w = (w + 1) % delaySamples;
                    }

                    e.de (ch, 1, len);
                    std::copy (buf.begin(), buf.end(), dest.begin() + pos);
                };

                for (int pos = 0; pos < total; pos += 512)
                {
                    const double t = pos / fs;
                    dsp::EmphasisSettings s;
                    s.lowDb = 12.0 * std::sin (dsp::twoPi * 0.7 * t);
                    s.highDb = -12.0 * std::sin (dsp::twoPi * 1.1 * t);
                    s.lowHz = 30.0 * std::pow (500.0 / 30.0, 0.5 + 0.5 * std::sin (dsp::twoPi * 0.3 * t));
                    s.highHz = 1000.0 * std::pow (12.0, 0.5 + 0.5 * std::cos (dsp::twoPi * 0.4 * t));
                    e.setSettings (s);
                    through (x, pos, std::min (512, total - pos), out);
                }

                double err = 0.0, ref = 0.0;

                for (int i = delaySamples; i < total; ++i)
                {
                    const double d = (double) out[(size_t) i] - x[(size_t) (i - delaySamples)];
                    err += d * d;
                    ref += (double) x[(size_t) (i - delaySamples)] * x[(size_t) (i - delaySamples)];
                }

                const double null = dsp::powerToDb (err / ref);
                check (becameActive && null < -100.0,
                       "around a pure delay the de-emphasis cancels the pre-emphasis while every control moves: residue "
                           + db (null) + " (limit -100 dB)");

                // Back at 0 dB both filters step aside, and the signal passes bit-exact again
                e.setSettings ({});
                const auto y = pinkNoise (2 * n, 4, -20.0);
                Vec flat ((size_t) (2 * n), 0.0f);

                for (int pos = 0; pos < 2 * n; pos += 512)
                    through (y, pos, std::min (512, 2 * n - pos), flat);

                bool exact = ! e.isActive();

                for (int i = n + delaySamples; i < 2 * n; ++i)
                    exact = exact && std::equal_to<float>() (flat[(size_t) i], y[(size_t) (i - delaySamples)]);

                check (exact, "back at 0 dB the emphasis steps aside within a second: the signal passes bit-exact");
            }

            // Around the tube and the tape. Where the stage is linear the response stays flat, and the
            // alignment tone (1 kHz) keeps its level at any drive.
            {
                const std::pair<const char*, dsp::EngineParams> stages[] = { { "tube", tubeOnly (dsp::TubeType::t12AX7, 6.0) },
                                                                             { "tape", tapeOnly (dsp::TapeSpeed::ips15, 0.0) } };
                double worstLow = 0.0, worstTone = 0.0;

                for (const auto& [name, base] : stages)
                {
                    const dsp::EngineParams shapes[] = { emphasised (base, 12.0, 120.0, 12.0, 4000.0), emphasised (base, -12.0, 300.0, -12.0, 2000.0) };

                    for (double f : { 60.0, 1000.0, 8000.0 })
                    {
                        const auto t = sine (n, fs, f, -50.0);
                        const double flatDb = toneDb (runEngine (t, t, fs, base).L, f, fs, n / 2, n / 2 - 1);

                        for (const auto& q : shapes)
                            worstLow = std::max (worstLow, std::abs (toneDb (runEngine (t, t, fs, q).L, f, fs, n / 2, n / 2 - 1) - flatDb));
                    }

                    for (double level : { -18.0, -6.0 })
                    {
                        const auto t = sine (n, fs, 1000.0, level);
                        const double flatDb = toneDb (runEngine (t, t, fs, base).L, 1000.0, fs, n / 2, n / 2 - 1);

                        for (const auto& q : shapes)
                            worstTone = std::max (worstTone, std::abs (toneDb (runEngine (t, t, fs, q).L, 1000.0, fs, n / 2, n / 2 - 1) - flatDb));
                    }

                    juce::ignoreUnused (name);
                }

                check (worstLow < 0.02, "at -50 dBFS (60 Hz, 1 kHz, 8 kHz) any emphasis leaves the response of the tube and the tape flat (within "
                                            + db (worstLow, 3) + ")");
                check (worstTone < 0.01, "a 1 kHz tone at -18 and -6 dBFS keeps its level with any emphasis (within " + db (worstTone, 4) + ")");
            }

            // What it is for: the boosted frequencies saturate first
            {
                const auto t = sine (n, fs, 100.0, -18.0);
                const auto base = tubeOnly (dsp::TubeType::t12AX7, 18.0);
                const double thdFlat = thd (runEngine (t, t, fs, base).L, 100.0, fs, n / 2, n / 2 - 1);
                const double thdUp = thd (runEngine (t, t, fs, emphasised (base, 6.0, 300.0, 0.0, 4000.0)).L, 100.0, fs, n / 2, n / 2 - 1);
                const double thdDown = thd (runEngine (t, t, fs, emphasised (base, -6.0, 300.0, 0.0, 4000.0)).L, 100.0, fs, n / 2, n / 2 - 1);
                std::printf ("    tube 12AX7 +18 dB, 100 Hz at -18 dBFS: THD %.2f %% with LOW -6 dB, %.2f %% flat, %.2f %% with LOW +6 dB (300 Hz)\n",
                             100.0 * thdDown, 100.0 * thdFlat, 100.0 * thdUp);
                check (thdUp > 1.6 * thdFlat && thdDown < thdFlat / 1.6, "LOW +6 dB drives the bass harder into the tube, LOW -6 dB spares it");

                const auto hf = sine (n, fs, 6000.0, -12.0);
                const auto tape = tapeOnly (dsp::TapeSpeed::ips15, 6.0);
                const double hfFlat = toneDb (runEngine (hf, hf, fs, tape).L, 6000.0, fs, n / 2, n / 2 - 1);
                const double hfUp = toneDb (runEngine (hf, hf, fs, emphasised (tape, 0.0, 120.0, 6.0, 3000.0)).L, 6000.0, fs, n / 2, n / 2 - 1);
                std::printf ("    tape 15 ips +6 dB, 6 kHz at -12 dBFS: %+.2f dB with HIGH +6 dB (3 kHz) compared with flat\n", hfUp - hfFlat);
                check (hfUp < hfFlat - 0.3, "HIGH +6 dB saturates the tape's treble sooner: a hot 6 kHz tone comes out "
                                                + db (hfFlat - hfUp, 2) + " lower");

                // As on a machine with pre-emphasis: a high boost before the tape, a cut after it, less hiss
                auto hiss = [&] (double highDb)
                {
                    auto p = emphasised (tapeOnly (dsp::TapeSpeed::ips15, 0.0), 0.0, 120.0, highDb, 3000.0);
                    p.tape.hissDb = -60.0;
                    const auto silence = Vec ((size_t) n, 0.0f);
                    return rmsDb (runEngine (silence, silence, fs, p).L, n / 2, n / 2 - 1);
                };

                const double hissFlat = hiss (0.0), hissUp = hiss (6.0);
                check (hissUp < hissFlat - 2.0, "the hiss follows the emphasis: " + db (hissFlat, 1) + "FS flat, " + db (hissUp, 1)
                                                    + "FS with HIGH +6 dB (3 kHz)");
            }
        }

        // The power stage. First the model against the data sheets' push-pull operating points (static,
        // a balanced drive, no coupling capacitors), then the stage in the chain.
        {
            struct Sheet
            {
                dsp::TubeType type;
                const char* source;
                double idleB, fullB, bias, peak, watts, thd, idle, plateFull, screenFull;   // V, V, V, V, W, -, A, A, A (per tube)
            };

            const Sheet sheets[] = {
                { dsp::TubeType::t6L6GC, "GE 6L6-GC class AB1, 450 V, screen 400 V, -37 V, 5.6k", 450.0, 450.0, -37.0, 35.0, 55.0, 0.018, 0.058, 0.105, -1.0 },
                { dsp::TubeType::tEL34, "Ei-RC EL34 push-pull, 425 V, screen through 1k, -38 V, 3.4k", 420.0, 400.0, -38.0, 27.0 * std::sqrt (2.0), 55.0, 0.05, 0.030, 0.120, 0.025 },
            };

            for (const auto& s : sheets)
            {
                const auto& tab = dsp::PentodeTable::get (s.type);
                const auto& sp = tab.getSpec();
                const double idle = tab.solve (s.bias, s.bias, s.idleB).ia;
                constexpr int N = 256;
                std::vector<double> va ((size_t) N);
                double plate = 0.0, screen = 0.0, watts = 0.0;

                for (int i = 0; i < N; ++i)
                {
                    const double x = std::sin (dsp::twoPi * (i + 0.5) / N);
                    const auto pt = tab.solve (s.bias + s.peak * x, s.bias - s.peak * x, s.fullB);
                    va[(size_t) i] = pt.va;
                    plate += pt.ia / N;
                    screen += 0.5 * pt.i2 / N;
                    watts += 4.0 * pt.va * pt.va / (N * sp.plateLoad);   // (2 Va)^2 / Raa: the plates swing in opposite directions
                }

                auto harmonic = [&va] (int k)
                {
                    double re = 0.0, im = 0.0;

                    for (int i = 0; i < N; ++i)
                    {
                        re += va[(size_t) i] * std::cos (dsp::twoPi * k * (i + 0.5) / N);
                        im += va[(size_t) i] * std::sin (dsp::twoPi * k * (i + 0.5) / N);
                    }

                    return std::hypot (re, im) * 2.0 / N;
                };

                const double h1 = harmonic (1);
                double distortion = 0.0, even = 0.0;

                for (int k = 2; k <= 15; ++k)
                {
                    const double a = harmonic (k) / h1;
                    distortion += a * a;

                    if (k % 2 == 0)
                        even = std::max (even, a);
                }

                distortion = std::sqrt (distortion);
                std::printf ("    %s: idle %.1f mA (data sheet %.0f), %.1f W (%.0f), THD %.2f %% (%.1f), plate current %.1f mA (%.0f)",
                             s.source, 1000.0 * idle, 1000.0 * s.idle, watts, s.watts, 100.0 * distortion, 100.0 * s.thd, 1000.0 * plate, 1000.0 * s.plateFull);

                if (s.screenFull > 0.0)
                    std::printf (", screen current %.1f mA (%.0f)", 1000.0 * screen, 1000.0 * s.screenFull);

                std::printf ("\n");
                const juce::String name (sp.name);
                check (std::abs (idle / s.idle - 1.0) < 0.03 && std::abs (watts / s.watts - 1.0) < 0.05 && std::abs (plate / s.plateFull - 1.0) < 0.05
                           && (s.screenFull < 0.0 || std::abs (screen / s.screenFull - 1.0) < 0.05),
                       name + ": idle current within 3 %; output power, plate and screen current at full drive within 5 % of the data sheet");
                check (std::abs (distortion / s.thd - 1.0) < 0.4, name + ": distortion at full power " + juce::String (100.0 * distortion, 2) + " % (data sheet "
                                                                        + juce::String (100.0 * s.thd, 1) + " %, limit 40 %)");
                check (even < 1.0e-5, name + ": with a balanced drive the even harmonics cancel (below -100 dB)");

                const double cold = tab.idleCurrentAt (tab.biasFor (-1.0)), nominal = tab.idleCurrentAt (tab.biasFor (0.0)), hot = tab.idleCurrentAt (tab.biasFor (1.0));
                check (std::abs (cold / (0.2 * sp.idleCurrent) - 1.0) < 0.005 && std::abs (nominal / sp.idleCurrent - 1.0) < 0.005
                           && std::abs (hot * sp.supply / sp.maxDissipation - 1.0) < 0.005,
                       name + ": BIAS -1 / 0 / +1 idles at " + juce::String (1000.0 * cold, 1) + " / " + juce::String (1000.0 * nominal, 1) + " / "
                           + juce::String (1000.0 * hot, 1) + " mA: a fifth of nominal, nominal, the plate's " + juce::String (sp.maxDissipation, 0) + " W limit");
            }

            // In the chain: level, harmonics, bias
            const auto tone = sine (n, fs, 1000.0, dsp::alignmentRmsDbfs);
            double worstLevel = 0.0;
            bool oddFirst = true, risingFromFull = true, crossover = true, secondBelowFull = true;
            juce::String belowFullLine;
            double h2At12[2][3] = {}, h3At12[2][3] = {};   // [6L6GC, EL34][BIAS -1, 0, +1]

            for (auto type : { dsp::TubeType::t6L6GC, dsp::TubeType::tEL34 })
            {
                double thdAt6[3] = {};
                const int ti = type == dsp::TubeType::tEL34 ? 1 : 0;

                for (int b = 0; b < 3; ++b)
                {
                    juce::String line;
                    double previous = -1.0;

                    for (double drive : { 0.0, 6.0, 12.0, 16.5, 18.0, 21.0, 22.5, 24.0, 30.0, 34.5 })
                    {
                        const auto r = runEngine (tone, tone, fs, tubeOnly (type, drive, b - 1.0));
                        double h2 = 0, h3 = 0;
                        const double d = thd (r.L, 1000.0, fs, n / 2, n / 2 - 1, &h2, &h3);
                        const double levelError = rmsDb (r.L, n / 2, n / 2 - 1) - dsp::alignmentRmsDbfs;   // total level, harmonics included
                        worstLevel = std::max (worstLevel, std::abs (levelError));

                        if (drive >= 21.0)
                        {
                            oddFirst = oddFirst && h3 > h2;

                            if (b == 1)
                            {
                                risingFromFull = risingFromFull && d > previous;
                                previous = d;
                            }
                        }
                        else if (type == dsp::TubeType::t6L6GC && b == 1)
                        {
                            secondBelowFull = secondBelowFull && h2 > h3;
                            belowFullLine << "  " << juce::String (drive, 1) << ": " << juce::String (dsp::gainToDb (h2), 1) << " / " << juce::String (dsp::gainToDb (h3), 1);
                        }

                        if (dsp::exactly (drive, 6.0))
                            thdAt6[b] = d;

                        if (dsp::exactly (drive, 12.0))
                        {
                            h2At12[ti][b] = h2;
                            h3At12[ti][b] = h3;
                        }

                        line << juce::String (drive, 1) << ": " << juce::String (100.0 * d, 2) << " % (" << juce::String (levelError, 2) << ")  ";
                    }

                    std::printf ("    %s BIAS %+d, THD (level error dB)  %s\n", dsp::PentodeTable::spec (type).name, b - 1, line.toRawUTF8());
                }

                crossover = crossover && thdAt6[0] > 2.0 * thdAt6[1];
                juce::String harmonics;

                for (int b = 0; b < 3; ++b)
                    harmonics << "  BIAS " << (b == 0 ? "-1" : (b == 1 ? "0" : "+1")) << ": " << juce::String (dsp::gainToDb (h2At12[ti][b]), 1)
                              << " / " << juce::String (dsp::gainToDb (h3At12[ti][b]), 1);

                std::printf ("    %s at +12 dB, H2 / H3 dB re the fundamental %s\n", dsp::PentodeTable::spec (type).name, harmonics.toRawUTF8());
            }

            const auto hDb = [] (double h) { return juce::String (dsp::gainToDb (h), 1) + " dB"; };
            check (worstLevel < 0.25, "power tubes: the alignment tone keeps its total level at every drive and bias, between the table's points too (worst "
                                          + db (worstLevel, 2) + ")");
            std::printf ("    6L6GC at the nominal bias below full power, H2 / H3 dB re the fundamental %s\n", belowFullLine.toRawUTF8());
            check (secondBelowFull, "6L6GC at the nominal bias below full power (0 to +18 dB): the 2nd harmonic is stronger than the 3rd (the pair is 2 % out of balance)");
            check (h3At12[1][1] > h2At12[1][1], "EL34 at the nominal bias: the 3rd harmonic leads already below full power (+12 dB: H3 " + hDb (h3At12[1][1])
                                                    + ", H2 " + hDb (h2At12[1][1]) + ")");
            check (h3At12[0][0] > h2At12[0][0] && h3At12[1][0] > h2At12[1][0] && h3At12[0][0] > 0.03 && h3At12[1][0] > 0.03,
                   "BIAS -1 at +12 dB: a strong 3rd harmonic, above the 2nd (6L6GC " + hDb (h3At12[0][0]) + ", EL34 " + hDb (h3At12[1][0]) + "; > -30.5 dB)");

            // Cold bias: the gain of the fundamental rises with the level, as the second tube joins in (cross-over)
            {
                juce::String line;
                double previousGain = -100.0;
                bool rising = true;

                for (double level : { -40.0, -30.0, -18.0, -10.0 })
                {
                    const auto t = sine (n, fs, 1000.0, level);
                    const double gain = toneDb (runEngine (t, t, fs, tubeOnly (dsp::TubeType::t6L6GC, 12.0, -1.0)).L, 1000.0, fs, n / 2, n / 2 - 1) - level;
                    rising = rising && gain > previousGain;
                    previousGain = gain;
                    line << " " << juce::String (level, 0) << " dBFS " << (gain >= 0.0 ? "+" : "") << juce::String (gain, 2) << " dB,";
                }

                check (rising, "6L6GC at BIAS -1 and +12 dB: the gain at 1 kHz rises with the level (cross-over):" + line.dropLastCharacters (1));
            }

            // Past full power the stage compresses: a note 8 dB above 0 VU gains less than the 0 VU tone
            {
                const auto gainAt = [&] (dsp::TubeType type, double drive, double level)
                {
                    const auto t = sine (n, fs, 1000.0, level);
                    return toneDb (runEngine (t, t, fs, tubeOnly (type, drive, 0.0)).L, 1000.0, fs, n / 2, n / 2 - 1) - level;
                };

                const double l6 = gainAt (dsp::TubeType::t6L6GC, 18.0, -10.0) - gainAt (dsp::TubeType::t6L6GC, 18.0, -18.0);
                const double el = gainAt (dsp::TubeType::tEL34, 24.0, -10.0) - gainAt (dsp::TubeType::tEL34, 24.0, -18.0);
                check (l6 < -2.0 && el < -2.0, "past full power the power tubes compress: 8 dB above 0 VU the gain falls by "
                                                   + juce::String (-l6, 1) + " dB (6L6GC at +18 dB) and " + juce::String (-el, 1) + " dB (EL34 at +24 dB; > 2 dB)");
            }

            // The drive's scale: at +21 dB the alignment tone's peaks swing the grids from the bias to 0 V,
            // the limit of class AB1, where the data sheets' full power is reached
            {
                double worstSwing = 0.0;

                for (auto type : { dsp::TubeType::t6L6GC, dsp::TubeType::tEL34 })
                {
                    const auto c = dsp::PowerStage::makeCurve ({ type, 21.0, 0.0 }, false);
                    const double swing = c.inScale * dsp::alignmentPeak() / std::abs (dsp::PentodeTable::get (type).biasFor (0.0));
                    worstSwing = std::max (worstSwing, std::abs (swing - 1.0));
                }

                check (worstSwing < 0.01, "power tubes at +21 dB: the 0 VU tone's peaks swing the grids from the bias to 0 V, full power in class AB1 (within "
                                              + juce::String (100.0 * worstSwing, 2) + " %)");
            }

            check (oddFirst, "power tubes from full power (+21 dB) up: the 3rd harmonic is stronger than the 2nd at every bias (push-pull)");
            check (risingFromFull, "power tubes at the nominal bias: from full power up the distortion rises with the drive");
            check (crossover, "power tubes at +6 dB: BIAS -1 (a fifth of the idle current) distorts more than twice as much as nominal (cross-over)");

            for (auto type : { dsp::TubeType::t6L6GC, dsp::TubeType::tEL34 })
            {
                const auto hf = sine ((int) fs, fs, 9000.0, -12.0);
                const double aliasDb = inharmonicDb (runEngine (hf, hf, fs, tubeOnly (type, 24.0)).L, fs);
                check (aliasDb < -70.0, juce::String (dsp::PentodeTable::spec (type).name) + ", 9 kHz at +24 dB drive: everything that is not a harmonic is "
                                            + db (aliasDb) + " re the fundamental (< -70 dB)");
            }

            const auto silence = Vec ((size_t) n, 0.0f);
            check (peakAbs (runEngine (silence, silence, fs, tubeOnly (dsp::TubeType::t6L6GC, 24.0)).L) < 1.0e-6
                       && peakAbs (runEngine (silence, silence, fs, tubeOnly (dsp::TubeType::tEL34, 24.0)).L) < 1.0e-6,
                   "power tubes: silence in, silence out");

            // The output tubes' own oversampling: the half-band filters between the sections' rate and
            // four times it, and the plate solve that stops after one Newton step where the equation is
            // linear (against a solution to the last bits)
            {
                auto gainDb = [] (const auto& f, double fOverRate)
                {
                    double h = 0.5;

                    for (size_t j = 0; j < f.taps.size(); ++j)
                        h += 2.0 * f.taps[j] * std::cos (dsp::twoPi * fOverRate * (2.0 * (double) j + 1.0));

                    return 20.0 * std::log10 (std::abs (h) + 1.0e-300);
                };

                const dsp::HalfBand<dsp::PowerStage::outerHalfBandM> outer (dsp::PowerStage::outerHalfBandBeta);
                const dsp::HalfBand<dsp::PowerStage::innerHalfBandM> inner (dsp::PowerStage::innerHalfBandBeta);
                double ripple = 0.0, stop = -400.0;

                for (double f = 0.0; f <= 24000.0; f += 50.0)
                    ripple = std::max ({ ripple, std::abs (gainDb (outer, f / 384000.0)), std::abs (gainDb (inner, f / 768000.0)) });

                for (double f = 168000.0; f <= 192000.0; f += 50.0)
                    stop = std::max (stop, gainDb (outer, f / 384000.0));

                for (double f = 360000.0; f <= 384000.0; f += 50.0)
                    stop = std::max (stop, gainDb (inner, f / 768000.0));

                check (ripple < 1.0e-4 && stop < -120.0, "power tubes' half-band filters: " + juce::String ((int) outer.taps.size() * 4 - 1) + " and "
                                                             + juce::String ((int) inner.taps.size() * 4 - 1) + " taps, ripple " + juce::String (ripple, 6)
                                                             + " dB up to 24 kHz, images and aliases of the band below 24 kHz at " + db (stop) + " (< -120 dB)");

                dsp::Random rng (11);
                double worst = 0.0;

                for (auto type : { dsp::TubeType::t6L6GC, dsp::TubeType::tEL34 })
                {
                    const auto& tab = dsp::PentodeTable::get (type);
                    const double B = tab.getSpec().supply, bias = tab.nominalBias;

                    for (int i = 0; i < 20000; ++i)
                    {
                        // Each tube anywhere from twice the bias (cut off) to its grid at 0 V, at any screen voltage
                        const double e2 = tab.eMin + rng.uniform() * (tab.eMax - tab.eMin);
                        const double ka = tab.k (2.0 * bias * rng.uniform(), e2), kb = tab.k (2.0 * bias * rng.uniform(), e2);
                        const double exact = tab.solvePlate (ka, kb, B, 0.0, 1.0e-15);
                        const double start = exact + 4.0 * (rng.uniform() - 0.5);   // within 2 V, as the extrapolation starts
                        worst = std::max (worst, std::abs (tab.solvePlate (ka, kb, B, start, 1.0e-7) - exact) / B);
                    }
                }

                check (worst < 1.0e-9, "power tubes' plate solve as the stage runs it: the same as a solution to the last bits within "
                                           + db (20.0 * std::log10 (worst + 1.0e-300)) + " of the supply (< -180 dB: below the float output's resolution)");
            }
        }
    }

    //==========================================================================
    std::printf ("\n13. Processing load (one core, stereo)\n");
    {
        for (double rate : { 44100.0, 48000.0, 96000.0 })
        {
            const auto x = musicLike ((int) (rate * (quick ? 4 : 10)), rate, 14, -14.0);
            dsp::EngineParams p;
            p.tape.wow = 0.2;
            p.tape.flutter = 0.2;
            p.tape.hissDb = -70.0;
            const auto t0 = std::chrono::steady_clock::now();
            const auto r = runEngine (x, x, rate, p);
            const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
            const double load = 100.0 * secs / (x.size() / rate);
            check (load < 30.0, juce::String (rate / 1000.0, 1) + " kHz, everything on: " + juce::String (load, 1) + " % of real time");
            juce::ignoreUnused (r);
        }

        {
            const auto x = musicLike ((int) (48000.0 * (quick ? 4 : 10)), 48000.0, 14, -14.0);
            dsp::EngineParams p;
            p.tube.type = dsp::TubeType::tEL34;
            p.tube.driveDb = 18.0;
            p.tape.wow = 0.2;
            p.tape.flutter = 0.2;
            p.tape.hissDb = -70.0;
            const auto t0 = std::chrono::steady_clock::now();
            const auto r = runEngine (x, x, 48000.0, p);
            const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
            const double load = 100.0 * secs / (x.size() / 48000.0);
            check (load < 30.0, "48.0 kHz, everything on with the EL34 at +18 dB: " + juce::String (load, 1) + " % of real time");
            juce::ignoreUnused (r);
        }
    }

    //==========================================================================
    std::printf ("\n14. Listening examples\n");
    {
        const auto m = musicLike ((int) (6 * fs), fs, 15, -16.0);
        writeWav (outDir.getChildFile ("00-original.wav"), m, m, fs);
        const auto a = runEngine (m, m, fs, codecOnly (48.0, 4));
        writeWav (outDir.getChildFile ("01-codec-48k.wav"), a.L, a.R, fs);
        auto rem = codecOnly (48.0, 4);
        rem.codec.listenRemoved = true;
        const auto b = runEngine (m, m, fs, rem);
        writeWav (outDir.getChildFile ("02-codec-48k-removed.wav"), b.L, b.R, fs);
        dsp::EngineParams all;
        all.tube.driveDb = 12.0;
        all.tape.driveDb = 6.0;
        all.tape.speed = dsp::TapeSpeed::ips7_5;
        all.codec.bitrateKbps = 96.0;
        const auto c = runEngine (m, m, fs, all);
        writeWav (outDir.getChildFile ("03-tube-tape-codec.wav"), c.L, c.R, fs);
        std::printf ("  written to %s\n", outDir.getFullPathName().toRawUTF8());
    }

    std::printf ("\n%s: %d failure(s)\n", failures == 0 ? "ALL PASSED" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}
