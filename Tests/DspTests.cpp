// Objective tests for the Slitage sound engine.
//
//   SlitageDspTests [outputDir] [--quick] [--calibrate]
//
// Every check compares a measurement with a number from a standard, a paper or the design
// (latency, level, bit rate, distortion, noise, speed deviation ...). The measurements are printed,
// so the calibration tables in the manual can be taken from this output.

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>
#include <juce_dsp/juce_dsp.h>

#include "dsp/Engine.h"

#include <algorithm>
#include <chrono>
#include <complex>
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
    p.tapeOn = false;
    p.codecOn = false;
    return p;
}

/** The cassette alone, without hiss, wear or azimuth error. The studio deck unless asked: the least
    flutter and the widest response. */
dsp::EngineParams cassetteOnly (dsp::TapeType type = dsp::TapeType::typeI, double drive = 0.0, dsp::Deck deck = dsp::Deck::studio, double bias = 0.0)
{
    auto p = allOff();
    p.tapeOn = true;
    p.tape.type = type;
    p.tape.deck = deck;
    p.tape.driveDb = drive;
    p.tape.bias = bias;
    p.tape.hissDb = -120.0;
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

    // The display's band levels, as power summed over the frames after the first four
    std::vector<double> edgeHz, signalPower, decodedPower;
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
            const auto& info = core.lastInfo;

            if (res.frames > 4)
            {
                res.edgeHz.assign (info.edgeHz.begin(), info.edgeHz.begin() + info.numBands + 1);
                res.signalPower.resize ((size_t) info.numBands, 0.0);
                res.decodedPower.resize ((size_t) info.numBands, 0.0);

                for (int b = 0; b < info.numBands; ++b)
                {
                    res.signalPower[(size_t) b] += std::pow (10.0, info.signalDb[(size_t) b] / 10.0);
                    res.decodedPower[(size_t) b] += std::pow (10.0, info.decodedDb[(size_t) b] / 10.0);
                }
            }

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

//==============================================================================
// Cassette measurements

/** The RBJ cookbook's band-pass with 0 dB at its peak (Filters.h has no band-pass). */
dsp::BiquadCoeffs bandpass (double fs, double f, double q)
{
    const double w = dsp::twoPi * f / fs, alpha = std::sin (w) / (2.0 * q);
    return dsp::design::normalise (alpha, 0.0, -alpha, 1.0 + alpha, -2.0 * std::cos (w), 1.0 - alpha);
}

/** Complex amplitude of the component at f (Blackman-Harris window), with its phase. */
std::complex<double> tonePhasor (const Vec& y, double f, double fs, int start, int len)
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

    return 2.0 * acc / wsum;
}

/** The speed of a recorded 3150 Hz tone (the test frequency of IEC 60386), sample by sample: the
    relative deviation of its instantaneous frequency. Complex demodulation, a fourth-order Butterworth
    lowpass at 400 Hz, then the phase's derivative. */
std::vector<double> speedOf (const Vec& y, double fs, double f0 = 3150.0)
{
    const auto lp1 = dsp::design::lowpass (fs, 400.0, 0.54119610), lp2 = dsp::design::lowpass (fs, 400.0, 1.30656296);
    dsp::BiquadState r1, r2, q1, q2;
    std::vector<double> speed (y.size(), 0.0);
    double previous = 0.0;

    for (size_t i = 0; i < y.size(); ++i)
    {
        const double ph = dsp::twoPi * f0 * (double) i / fs;
        const double re = r2.process (lp2, r1.process (lp1, y[i] * std::cos (ph)));
        const double im = q2.process (lp2, q1.process (lp1, -y[i] * std::sin (ph)));
        const double phase = std::atan2 (im, re);
        double d = phase - previous;

        while (d > dsp::pi)
            d -= dsp::twoPi;

        while (d < -dsp::pi)
            d += dsp::twoPi;

        previous = phase;
        speed[i] = d * fs / (dsp::twoPi * f0);
    }

    return speed;
}

/** A speed signal from `from` to `to`: weighted RMS (IEC 60386 weighting), the largest slow deviation
    (below 2 Hz: wow) and the largest fast one (above 4 Hz: flutter). The filters run from the start. */
struct SpeedStats
{
    double weightedRms = 0.0, wowPeak = 0.0, flutterPeak = 0.0;
};

SpeedStats speedStats (const std::vector<double>& s, double fs, int from, int to)
{
    const auto w = bandpass (fs, 4.0, 2.0 / 3.0);
    const auto lo = dsp::design::lowpass (fs, 2.0, 0.7071), hi = dsp::design::highpass (fs, 4.0, 0.7071);
    dsp::BiquadState sw, sl, sh;
    SpeedStats r;
    double acc = 0.0;
    int count = 0;

    for (int i = 0; i < std::min (to, (int) s.size()); ++i)
    {
        const double a = sw.process (w, s[(size_t) i]), b = sl.process (lo, s[(size_t) i]), c = sh.process (hi, s[(size_t) i]);

        if (i >= from)
        {
            acc += a * a;
            ++count;
            r.wowPeak = std::max (r.wowPeak, std::abs (b));
            r.flutterPeak = std::max (r.flutterPeak, std::abs (c));
        }
    }

    r.weightedRms = std::sqrt (acc / std::max (1, count));
    return r;
}

//==============================================================================
// Calibration of the tape types (--calibrate)

/** The steady-state fundamental and third harmonic of the magnetisation for a sine of peak field a. The
    hysteresis does not depend on the rate; 256 samples a cycle. */
struct Harmonics
{
    double f1 = 0.0, h3 = 0.0;
};

Harmonics magnetisation (double a, double c)
{
    constexpr int perCycle = 256, cycles = 6, measured = 2;
    dsp::Hysteresis hyst;
    dsp::Hysteresis::Params p;
    p.c = c;
    std::vector<double> m ((size_t) (perCycle * measured));

    for (int i = 0; i < perCycle * cycles; ++i)
    {
        const double y = hyst.process (a * std::sin (dsp::twoPi * (i + 1) / perCycle), p);
        const int k = i - perCycle * (cycles - measured);

        if (k >= 0)
            m[(size_t) k] = y;
    }

    auto harmonic = [&m] (int hn)
    {
        std::complex<double> acc;

        for (size_t i = 0; i < m.size(); ++i)
            acc += m[i] * std::polar (1.0, -dsp::twoPi * hn * measured * (double) (i + 1) / (double) m.size());

        return 2.0 * std::abs (acc) / (double) m.size();
    };

    return { harmonic (1), harmonic (3) };
}

/** The record equalisation's gain at f for a treble time constant tau (as TapeStage::recordEqualisationDb). */
double recordGain (double tau, double f)
{
    const std::complex<double> s (0.0, dsp::twoPi * f);
    const auto treble = (1.0 + s * tau) / (1.0 + s * tau / dsp::TapeTuning::maxRecordBoost);
    const auto bass = (1.0 + s * dsp::TapeTuning::lowTau) / (1.0 / dsp::TapeTuning::maxLowBoost + s * dsp::TapeTuning::lowTau);
    return std::abs (treble * bass);
}

/** MOL from the magnetisation alone: the 400 Hz output where the output's 3rd harmonic reaches 3 %,
    re the output at the reference level. The replay equalisation lowers the harmonic (1200 Hz) by
    |P(1200)| / |P(400)| relative to the fundamental. */
double molOf (double scale, double tau)
{
    const double c = dsp::TapeStage::reversibility (0.0);
    const double p400 = recordGain (tau, 400.0), p1200 = recordGain (tau, 1200.0);
    const double limit = 0.03 * p1200 / p400, a0 = scale * p400 * dsp::alignmentPeak();
    double lo = std::log (a0 * 0.01), hi = std::log (a0 * 1000.0);

    for (int i = 0; i < 50; ++i)
    {
        const double mid = 0.5 * (lo + hi);
        const auto h = magnetisation (std::exp (mid), c);
        (h.h3 / h.f1 < limit ? lo : hi) = mid;
    }

    return dsp::gainToDb (magnetisation (std::exp (0.5 * (lo + hi)), c).f1 / magnetisation (a0, c).f1);
}

/** SOL from the magnetisation alone: the 10 kHz output with the input 30 dB above the reference level,
    re what the small-signal gain (at -30 dB) would give. */
double solOf (double scale, double tau)
{
    const double c = dsp::TapeStage::reversibility (0.0), x = scale * recordGain (tau, 10000.0) * dsp::alignmentPeak();
    return dsp::gainToDb (magnetisation (x * dsp::dbToGain (30.0), c).f1 / magnetisation (x * dsp::dbToGain (-30.0), c).f1) - 30.0;
}

/** Finds each type's field scale and record time constant (TapeTypeSpec) for its MOL and SOL targets. */
void calibrateTypes()
{
    std::printf ("Calibrating the tape types to their MOL and SOL targets\n");

    for (int t = 0; t < dsp::numTapeTypes; ++t)
    {
        const auto& spec = dsp::tapeTypeSpec ((dsp::TapeType) t);

        auto scaleFor = [&spec] (double tau)
        {
            double lo = std::log (0.05), hi = std::log (200.0);

            for (int i = 0; i < 40; ++i)
            {
                const double mid = 0.5 * (lo + hi);
                (molOf (std::exp (mid), tau) > spec.molDb ? lo : hi) = mid;   // more field, lower MOL
            }

            return std::exp (0.5 * (lo + hi));
        };

        // The SOL against the time constant has a lowest point: a longer one lifts the treble more, until
        // the lift reaches its limit and the midrange is lifted too. The record equalisation lifts the
        // treble, so the time constant is searched on the treble side of that point.
        double lowest = 1.0e9, tauLowest = 0.0;

        for (double tau = 20.0e-6; tau < 3000.0e-6; tau *= 1.08)
        {
            const double sol = solOf (scaleFor (tau), tau);

            if (sol < lowest)
            {
                lowest = sol;
                tauLowest = tau;
            }
        }

        if (lowest > spec.solDb)
        {
            std::printf ("  %s: the lowest SOL the record equalisation reaches is %+.2f dB (target %+.1f): raise its limit\n", spec.name, lowest, spec.solDb);
            continue;
        }

        double lo = std::log (10.0e-6), hi = std::log (tauLowest);

        for (int i = 0; i < 30; ++i)
        {
            const double mid = 0.5 * (lo + hi);
            (solOf (scaleFor (std::exp (mid)), std::exp (mid)) > spec.solDb ? lo : hi) = mid;   // more treble lift, lower SOL
        }

        const double tau = std::exp (0.5 * (lo + hi)), scale = scaleFor (tau);
        std::printf ("  %s: fieldScale %.5f, recordTau %.3f us  ->  MOL %+.2f dB (target %+.1f), SOL %+.2f dB (target %+.1f); treble lift at 10 kHz %+.1f dB\n",
                     spec.name, scale, tau * 1.0e6, molOf (scale, tau), spec.molDb, solOf (scale, tau), spec.solDb,
                     dsp::gainToDb (recordGain (tau, 10000.0)));
    }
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

        if (a == "--calibrate")
        {
            calibrateTypes();
            return 0;
        }

        if (a == "--quick") quick = true;
        else outDir = juce::File (a);
    }

    outDir.createDirectory();
    juce::ScopedNoDenormals noDenormals;
    const double fs = 48000.0;
    std::printf ("Slitage DSP tests  (output: %s)\n\n", outDir.getFullPathName().toRawUTF8());

    const dsp::TapeType types[] = { dsp::TapeType::typeI, dsp::TapeType::typeII, dsp::TapeType::typeIV };
    const dsp::Deck decks[] = { dsp::Deck::studio, dsp::Deck::home, dsp::Deck::portable };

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
            check (maxDiff (r.L, x) == 0.0, juce::String (rate / 1000.0, 1) + " kHz, both sections off: bit-exact delay of "
                                                + juce::String (lat) + " samples (" + juce::String (1000.0 * lat / rate, 1) + " ms)");
        }

        const auto x = pinkNoise ((int) (0.6 * fs), 4, -20.0);
        {
            auto mix0 = codecOnly (64.0);
            mix0.tapeOn = true;
            mix0.tape.hissDb = -60.0;
            mix0.tape.wear = 1.0;
            mix0.tape.azimuthArcmin = 20.0;
            mix0.tape.generations = 5;
            mix0.mix = 0.0;
            check (maxDiff (runEngine (x, x, fs, mix0).L, x) == 0.0, "mix 0 %: the dry signal is bit-exact, whatever is switched on");
        }

        // Both orders of the chain: the same latency, and bit-exact with the sections off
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

            check (same && exact, "both orders of the chain: the same latency (" + juce::String (firstLatency)
                                      + " samples) and a bit-exact delay with the sections off");
        }

        // The processed paths. The codec is a fixed delay: the best-matching lag of noise from 2 to 8 kHz
        // must be 0, that is, within half a sample (the peak of the cross-correlation, between the samples
        // by a parabola).
        Vec band = whiteNoise ((int) (0.6 * fs), 5, -20.0);
        {
            const auto h1 = dsp::design::highpass (fs, 2000.0, 0.54119610), h2 = dsp::design::highpass (fs, 2000.0, 1.30656296);
            const auto l1 = dsp::design::lowpass (fs, 8000.0, 0.54119610), l2 = dsp::design::lowpass (fs, 8000.0, 1.30656296);
            dsp::BiquadState s1, s2, s3, s4;

            for (auto& v : band)
                v = (float) s4.process (l2, s3.process (l1, s2.process (h2, s1.process (h1, v))));
        }

        auto lagOf = [&] (const dsp::EngineParams& p)
        {
            const auto& x = band;
            const auto r = runEngine (x, x, fs, p);
            std::array<double, 129> corr {};
            int best = 0;

            for (int lag = -64; lag <= 64; ++lag)
            {
                double c = 0.0;

                for (int i = 4096; i < (int) x.size() - 4096; ++i)
                    c += (double) r.L[(size_t) i] * x[(size_t) (i - lag)];

                corr[(size_t) (lag + 64)] = c;

                if (c > corr[(size_t) (best + 64)])
                    best = lag;
            }

            if (best <= -64 || best >= 64)
                return (double) best;

            const double a = corr[(size_t) (best + 63)], b = corr[(size_t) (best + 64)], c = corr[(size_t) (best + 65)];
            const double den = a - 2.0 * b + c;
            return best + (std::abs (den) > 0.0 ? 0.5 * (a - c) / den : 0.0);
        };

        // The cassette's delay moves with its flutter (the Portable deck: up to about 8 samples either way at
        // 48 kHz), which smears the cross-correlation, and below 2 kHz its low-frequency roll-off turns the
        // phase, as a real deck's does: part of its sound, not a delay. So its alignment is its mean delay
        // at 3 kHz, where a comb filter against the dry signal would be heard: a 3 kHz tone, demodulated
        // against the input (fourth-order Butterworth lowpass at 300 Hz), its phase difference unwrapped
        // sample by sample and averaged with a Hann window over 3.5 s. The cross-correlation picks the
        // right period of the tone (16 samples).
        auto toneLagOf = [&] (const dsp::EngineParams& p)
        {
            constexpr double f0 = 3000.0;
            const int n = (int) (4.0 * fs), from = (int) (0.4 * fs), to = n - (int) (0.1 * fs);
            const auto x = sine (n, fs, f0, -20.0);
            const auto r = runEngine (x, x, fs, p);
            const auto lp1 = dsp::design::lowpass (fs, 300.0, 0.54119610), lp2 = dsp::design::lowpass (fs, 300.0, 1.30656296);
            std::array<dsp::BiquadState, 8> st;
            double prev = 0.0, unwrapped = 0.0, acc = 0.0, wsum = 0.0;

            for (int i = 0; i < to; ++i)
            {
                const auto ref = std::polar (1.0, -dsp::twoPi * f0 * i / fs);
                const auto lowpass = [&] (std::complex<double> v, size_t k)
                {
                    const double re = st[k + 1].process (lp2, st[k].process (lp1, v.real()));
                    const double im = st[k + 3].process (lp2, st[k + 2].process (lp1, v.imag()));
                    return std::complex<double> (re, im);
                };
                const auto yb = lowpass ((double) r.L[(size_t) i] * ref, 0), xb = lowpass ((double) x[(size_t) i] * ref, 4);
                const double ph = std::arg (yb * std::conj (xb));
                unwrapped += std::remainder (ph - prev, dsp::twoPi);
                prev = ph;

                if (i >= from)
                {
                    const double w = 0.5 - 0.5 * std::cos (dsp::twoPi * (i - from) / (to - from));
                    acc += w * unwrapped;
                    wsum += w;
                }
            }

            const double period = fs / f0, coarse = lagOf (p);
            double lag = -acc / wsum / dsp::twoPi * period;
            lag += period * std::round ((coarse - lag) / period);
            return lag;
        };

        auto aligned = [] (double lag) { return std::abs (lag) < 0.5; };
        auto lagText = [] (double lag) { return juce::String (lag, 2); };

        for (int b = 0; b < dsp::numCodecBlocks; ++b)
        {
            const double lag = lagOf (codecOnly (256.0, b));
            check (aligned (lag), "codec, block " + juce::String (dsp::codecBlockMs (b, fs), 1) + " ms: aligned (lag " + lagText (lag) + " samples)");
        }

        {
            bool every = true;
            double worst = 0.0;

            for (auto t : types)
                for (auto d : decks)
                {
                    const double lag = toneLagOf (cassetteOnly (t, 0.0, d));
                    every = every && aligned (lag);
                    worst = std::abs (lag) > std::abs (worst) ? lag : worst;
                }

            check (every, "cassette, every tape type on every deck: aligned (largest lag " + lagText (worst) + " samples)");

            auto copies = cassetteOnly (dsp::TapeType::typeII, 6.0, dsp::Deck::home);
            copies.tape.generations = 5;
            copies.tape.wear = 0.5;
            const double lag = toneLagOf (copies);
            check (aligned (lag), "cassette, 5th generation with wear: aligned (lag " + lagText (lag) + " samples)");
        }

        {
            bool every = true;
            juce::String lags;

            for (int c = 0; c < dsp::numChainOrders; ++c)
            {
                auto all = codecOnly (256.0);
                all.tapeOn = true;
                all.chain = c;
                const double lag = toneLagOf (all);
                every = every && aligned (lag);
                lags << (c == 0 ? "" : " and ") << lagText (lag);
            }

            check (every, "both orders with both sections on: aligned (lag " + lags + " samples)");
        }

        // ---- Low latency: the codec leaves the chain and the cassette's wow/flutter delay is 1.5 ms
        auto lowOf = [] (dsp::EngineParams p) { p.lowLatency = true; return p; };

        for (double rate : { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 })
        {
            const auto xr = pinkNoise ((int) (0.4 * rate), 3, -20.0);
            int lat = 0;
            const auto r = runEngine (xr, xr, rate, lowOf (allOff()), 512, {}, &lat);
            const double ms = 1000.0 * lat / rate;
            check (maxDiff (r.L, xr) == 0.0 && ms < 5.0, "low latency, " + juce::String (rate / 1000.0, 1) + " kHz, both sections off: bit-exact delay of "
                                                        + juce::String (lat) + " samples (" + juce::String (ms, 2) + " ms; design < 5 ms)");
        }

        {
            auto codecSwitchedOn = lowOf (allOff());
            codecSwitchedOn.codecOn = true;
            check (maxDiff (runEngine (x, x, fs, codecSwitchedOn).L, x) == 0.0, "low latency with the codec switched on: still a bit-exact delay (the codec is out of the chain)");
        }

        {
            const double lag = toneLagOf (lowOf (cassetteOnly()));
            check (aligned (lag), "low latency: the cassette is aligned (lag " + lagText (lag) + " samples)");
        }

        {
            bool lowAligned = true, lowExact = true;

            for (int c = 0; c < dsp::numChainOrders; ++c)
            {
                auto all = lowOf (codecOnly (256.0));
                all.tapeOn = true;
                all.chain = c;
                lowAligned = lowAligned && aligned (toneLagOf (all));

                auto off = lowOf (allOff());
                off.chain = c;
                lowExact = lowExact && maxDiff (runEngine (x, x, fs, off).L, x) == 0.0;
            }

            check (lowAligned && lowExact, "low latency, both orders: aligned with the sections on, bit-exact with them off");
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

            // Both sections off: the output is the input delayed by the latency of the moment, bit for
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

            // Both sections on: no click, and the tone comes back at the level of a fresh start in that mode
            dsp::EngineParams on;   // cassette and codec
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

            check (during < 1.5 * steady, "switching with both sections on: largest step between samples " + juce::String (during, 4)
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

        // The display: what the decoder gets back of each band, next to what came in
        auto bandSum = [&r] (const std::vector<double>& power, double lo, double hi)
        {
            double sum = 0.0;

            for (size_t b = 0; b + 1 < r.edgeHz.size(); ++b)
                if (r.edgeHz[b] >= lo && r.edgeHz[b + 1] <= hi)
                    sum += power[b];

            return sum;
        };

        const double shownPass = 10.0 * std::log10 (bandSum (r.decodedPower, 200.0, 4000.0) / bandSum (r.signalPower, 200.0, 4000.0));
        // The bands that lie wholly above the 17 kHz lowpass
        const double shownStop = 10.0 * std::log10 (bandSum (r.decodedPower, 17000.0, 0.5 * fs) / bandSum (r.signalPower, 17000.0, 0.5 * fs) + 1.0e-30);
        check (std::abs (shownPass - pass) < 0.5 && shownStop < -100.0,
               "the display's decoded level per band: " + db (shownPass, 2) + " re the input at 200 Hz - 4 kHz (the output: " + db (pass, 2)
                   + "), " + db (shownStop) + " in the bands above the lowpass");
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
    //==========================================================================
    std::printf ("\n8. Tapes: maximum output level, treble saturation, response and hiss\n");
    {
        const int n = (int) fs;

        // MOL: the 400 Hz level where the 3rd harmonic of the output reaches 3 %, as the output's level re
        // the output at the reference level (0 dB = 200 nWb/m). SOL: the 10 kHz output with the input
        // 30 dB above the reference, re what the gain at -30 dB gives. The studio deck, no hiss.
        for (auto type : types)
        {
            const auto& spec = dsp::tapeTypeSpec (type);

            auto h3At = [&] (double levelDb, double& outDb)
            {
                const auto s = sine (n / 2, fs, 400.0, dsp::alignmentRmsDbfs + levelDb);
                const auto r = runEngine (s, s, fs, cassetteOnly (type));
                double h3 = 0.0;
                thd (r.L, 400.0, fs, n / 4, n / 4 - 1, nullptr, &h3);
                outDb = toneDb (r.L, 400.0, fs, n / 4, n / 4 - 1);
                return h3;
            };

            double reference = 0.0, out = 0.0, lo = -6.0, hi = 20.0;
            h3At (0.0, reference);

            for (int i = 0; i < 14; ++i)
            {
                const double mid = 0.5 * (lo + hi);
                (h3At (mid, out) < 0.03 ? lo : hi) = mid;
            }

            h3At (0.5 * (lo + hi), out);
            const double mol = out - reference;

            const auto big = sine (n / 2, fs, 10000.0, dsp::alignmentRmsDbfs + 30.0);
            const auto small = sine (n / 2, fs, 10000.0, dsp::alignmentRmsDbfs - 30.0);
            const double sol = rmsDb (runEngine (big, big, fs, cassetteOnly (type)).L, n / 4, n / 4 - 1)
                             - rmsDb (runEngine (small, small, fs, cassetteOnly (type)).L, n / 4, n / 4 - 1) - 30.0;

            check (std::abs (mol - spec.molDb) < 0.5 && std::abs (sol - spec.solDb) < 1.0,
                   juce::String (spec.name) + ": MOL " + db (mol, 2) + " (data " + db (spec.molDb) + ", within 0.5 dB), SOL 10 kHz " + db (sol, 2)
                       + " (data " + db (spec.solDb) + ", within 1 dB), re 200 nWb/m");
        }

        // Treble saturation without aliasing. A saturated tape's harmonics reach far above half the
        // stage's rate and fold back into the audio band; the tape's magnetisation is passed on as its
        // mean over each sample (Hysteresis), a lowpass before the sampling. A 9 kHz tone 6 and 12 dB above
        // the reference level (15 and 21 dB above the tapes' SOL): everything below 20 kHz that is not a
        // harmonic, re the tone.
        for (auto type : types)
        {
            auto aliasAt = [&] (double levelDb)
            {
                const auto s9 = sine (2 * n, fs, 9000.0, dsp::alignmentRmsDbfs + levelDb);
                return inharmonicDb (runEngine (s9, s9, fs, cassetteOnly (type)).L, fs);
            };

            const double at6 = aliasAt (6.0), at12 = aliasAt (12.0);
            check (at6 < -60.0 && at12 < -50.0, juce::String (dsp::tapeTypeSpec (type).name) + ", 9 kHz 6 dB above the reference: aliasing " + db (at6)
                                                     + ", 12 dB above: " + db (at12) + " re the tone (design: below -60 and -50 dB)");
        }

        // The record and replay equalisation cancel: at a low level every tape has the deck's response
        {
            const auto k = sine (n, fs, 1000.0, dsp::alignmentRmsDbfs - 30.0);
            double ref[3] = {}, worst = 0.0;

            for (int i = 0; i < 3; ++i)
                ref[i] = rmsDb (runEngine (k, k, fs, cassetteOnly (types[i])).L, n / 2, n / 2 - 1);

            for (double f : { 40.0, 100.0, 4000.0, 10000.0, 16000.0 })
            {
                const auto t = sine (n, fs, f, dsp::alignmentRmsDbfs - 30.0);
                double first = 0.0;

                for (int i = 0; i < 3; ++i)
                {
                    const double rel = rmsDb (runEngine (t, t, fs, cassetteOnly (types[i])).L, n / 2, n / 2 - 1) - ref[i];

                    if (i == 0)
                        first = rel;
                    else
                        worst = std::max (worst, std::abs (rel - first));
                }
            }

            check (worst < 0.2, "at -30 dB the three tapes give the same response, 40 Hz - 16 kHz (within " + db (worst, 3) + "): the equalisation cancels");
        }

        // Hiss: the level is set in dBFS; the replay equalisation colours it
        {
            const auto silence = Vec ((size_t) (2 * fs), 0.0f);
            double worstLevel = 0.0;
            std::vector<double> spectra[3];
            int k = 0;

            for (auto type : types)
            {
                auto p = cassetteOnly (type, 0.0, dsp::Deck::studio);
                p.tape.hissDb = -60.0;
                const auto r = runEngine (silence, silence, fs, p);
                worstLevel = std::max (worstLevel, std::abs (rmsDb (r.L, (int) fs / 2) + 60.0));
                spectra[k++] = powerSpectrum (r.L, (int) fs / 2, (int) (1.5 * fs) - 1, 13);
            }

            check (worstLevel < 1.0, "hiss set to -60 dBFS measures -60 dBFS with every tape (within " + db (worstLevel, 2) + ")");

            auto tilt = [&] (const std::vector<double>& P) { return 10.0 * std::log10 (bandPower (P, fs, 9500.0, 10500.0) / bandPower (P, fs, 950.0, 1050.0)); };
            const double measured = tilt (spectra[0]) - tilt (spectra[1]);
            const double expected = (dsp::TapeStage::hissShapeDb (dsp::TapeType::typeI, 10000.0) - dsp::TapeStage::hissShapeDb (dsp::TapeType::typeI, 1000.0))
                                  - (dsp::TapeStage::hissShapeDb (dsp::TapeType::typeII, 10000.0) - dsp::TapeStage::hissShapeDb (dsp::TapeType::typeII, 1000.0));
            const double metal = tilt (spectra[2]) - tilt (spectra[1]);
            check (std::abs (measured - expected) < 1.0 && std::abs (metal) < 0.5,
                   "Type I hiss is " + db (measured, 1) + " brighter at 10 kHz than Type II (replay 120 against 70 us: " + db (expected, 1)
                       + "); Type IV the same as Type II (" + db (metal, 2) + ")");

            // Recording hotter raises the music on the tape (by a little less than the record level, as the
            // tape compresses) and the output is compensated for it, so the hiss falls by as much.
            auto p = cassetteOnly (dsp::TapeType::typeI, 0.0, dsp::Deck::home);
            p.tape.hissDb = -60.0;
            const double h0 = rmsDb (runEngine (silence, silence, fs, p).L, (int) fs / 2);
            p.tape.driveDb = 6.0;
            const double h6 = rmsDb (runEngine (silence, silence, fs, p).L, (int) fs / 2);
            const double rise = dsp::gainToDb (dsp::TapeStage::toneInfo (dsp::TapeType::typeI, 0.0, 0.0).comp
                                               / dsp::TapeStage::toneInfo (dsp::TapeType::typeI, 6.0, 0.0).comp);
            check (std::abs (h0 - h6 - rise) < 0.05, "REC LEVEL +6 dB: the hiss falls by " + db (h0 - h6, 2) + ", as much as the reference tone rises on the tape ("
                                                         + db (rise, 2) + ")");
        }

        // Rec level and bias
        {
            const auto tone = sine (n, fs, 1000.0, dsp::alignmentRmsDbfs);
            double previous = 0.0;
            bool rising = true;
            juce::String line;

            for (double drive : { 0.0, 4.0, 8.0, 12.0 })
            {
                const double d = thd (runEngine (tone, tone, fs, cassetteOnly (dsp::TapeType::typeI, drive)).L, 1000.0, fs, n / 2, n / 2 - 1);
                rising = rising && d > previous;
                previous = d;
                line << juce::String (drive, 0) << " dB: " << juce::String (100.0 * d, 2) << " %   ";
            }

            std::printf ("    Type I, 1 kHz reference tone, THD at REC LEVEL  %s\n", line.toRawUTF8());
            check (rising, "the distortion rises with the record level");

            const auto t6 = sine (n, fs, 1000.0, dsp::alignmentRmsDbfs + 6.0);
            double d[3];
            const double biases[3] = { -1.0, 0.0, 1.0 };

            for (int i = 0; i < 3; ++i)
                d[i] = thd (runEngine (t6, t6, fs, cassetteOnly (dsp::TapeType::typeI, 0.0, dsp::Deck::studio, biases[i])).L, 1000.0, fs, n / 2, n / 2 - 1);

            check (d[0] > d[1] && d[1] > d[2], "+6 dB: under-bias distorts most, over-bias least (" + juce::String (100 * d[0], 2) + " / " + juce::String (100 * d[1], 2) + " / "
                                                   + juce::String (100 * d[2], 2) + " %)");

            const double over = dsp::TapeStage::responseDb (dsp::Deck::studio, 1.0, 10000.0) - dsp::TapeStage::responseDb (dsp::Deck::studio, 0.0, 10000.0);
            const double under = dsp::TapeStage::responseDb (dsp::Deck::studio, -1.0, 10000.0) - dsp::TapeStage::responseDb (dsp::Deck::studio, 0.0, 10000.0);
            check (over < -2.0 && under > 0.5, "10 kHz: over-bias " + db (over) + ", under-bias " + db (under) + " (over-biasing erases short wavelengths)");

            // The output is compensated for the record level and the bias (by a table of the reference tone,
            // simulated once with the full model): the reference tone comes out at the level it went in, on
            // every tape and every deck.
            {
                const int m = n / 2;
                const auto shortTone = sine (m, fs, 1000.0, dsp::alignmentRmsDbfs);
                double worst = 0.0;
                juce::String worstCase;
                int cases = 0;

                auto measure = [&] (dsp::TapeType type, double drive, dsp::Deck deck, double bias)
                {
                    const auto r = runEngine (shortTone, shortTone, fs, cassetteOnly (type, drive, deck, bias));
                    const double e = rmsDb (r.L, m / 2, m / 2 - 1) - dsp::alignmentRmsDbfs;
                    ++cases;

                    if (std::abs (e) > worst)
                    {
                        worst = std::abs (e);
                        worstCase = juce::String (dsp::tapeTypeSpec (type).name) + ", " + juce::String (drive, 0) + " dB, bias "
                                    + juce::String (juce::roundToInt (100 * bias)) + " %, " + dsp::deckSpec (deck).name + ": " + db (e, 2);
                    }
                };

                for (const auto type : { dsp::TapeType::typeI, dsp::TapeType::typeII, dsp::TapeType::typeIV })
                {
                    for (const double drive : { -12.0, -6.0, 0.0, 6.0, 12.0, 18.0, 24.0 })
                        for (const double bias : { -1.0, 0.0, 1.0 })
                            measure (type, drive, dsp::Deck::home, bias);

                    measure (type, 0.0, dsp::Deck::studio, 0.0);
                    measure (type, 0.0, dsp::Deck::portable, 0.0);
                }

                check (worst < 0.05, "REC LEVEL -12 to +24 dB, BIAS -100 to +100 %, every tape and deck: the reference tone keeps its level within "
                                        + db (worst, 2) + " (" + juce::String (cases) + " cases; the largest: " + worstCase + ")");

                // Copies: each generation is aligned for a clean tone at the reference level. A tone recorded hot
                // comes off the tape with rounded peaks, so the next copy saturates it less and it comes out a
                // little louder with every copy (the total RMS: the transports' flutter spreads the tone).
                juce::String line;
                std::array<double, 6> at0 {}, at6 {};

                for (int g = 1; g <= 5; ++g)
                {
                    for (const double drive : { 0.0, 6.0 })
                    {
                        auto pg = cassetteOnly (dsp::TapeType::typeI, drive, dsp::Deck::home);
                        pg.tape.generations = g;
                        const auto r = runEngine (shortTone, shortTone, fs, pg);
                        (drive > 0.0 ? at6 : at0)[(size_t) g] = rmsDb (r.L, m / 2, m / 2 - 1) - dsp::alignmentRmsDbfs;
                    }

                    line << juce::String (g) << ": " << db (at0[(size_t) g], 2) << " / " << db (at6[(size_t) g], 2) << "   ";
                }

                std::printf ("    Type I, home deck, the reference tone after each generation at REC LEVEL 0 / +6 dB  %s\n", line.toRawUTF8());
                bool growing = true;

                for (int g = 2; g <= 5; ++g)
                    growing = growing && at6[(size_t) g] > at6[(size_t) g - 1];

                check (std::abs (at0[1]) < 0.05 && std::abs (at0[5]) < 0.15 && growing && at6[5] < 0.6,
                       "copies at REC LEVEL 0 dB keep the reference tone within 0.15 dB up to the 5th generation (" + db (at0[5], 2)
                           + "); recorded 6 dB hot, each copy saturates the rounded tone less (5th: " + db (at6[5], 2) + ")");
            }
        }
    }

    //==========================================================================
    std::printf ("\n9. Decks: frequency response and wow & flutter\n");
    {
        const int n = (int) fs;

        // The response at -30 dB: 3 dB down at the deck's limits, as designed
        for (auto deck : decks)
        {
            const auto& spec = dsp::deckSpec (deck);
            const auto k = sine (n, fs, 1000.0, dsp::alignmentRmsDbfs - 30.0);
            const double ref = rmsDb (runEngine (k, k, fs, cassetteOnly (dsp::TapeType::typeI, 0.0, deck)).L, n / 2, n / 2 - 1);
            double worst = 0.0, atLow = 0.0, atHigh = 0.0;
            juce::String line;

            for (double f : { spec.lowHz, 63.0, 100.0, 250.0, 4000.0, 8000.0, spec.highHz })
            {
                const auto t = sine (n, fs, f, dsp::alignmentRmsDbfs - 30.0);
                const double measured = rmsDb (runEngine (t, t, fs, cassetteOnly (dsp::TapeType::typeI, 0.0, deck)).L, n / 2, n / 2 - 1) - ref;
                worst = std::max (worst, std::abs (measured - dsp::TapeStage::responseDb (deck, 0.0, f)));

                if (dsp::exactly (f, spec.lowHz)) atLow = measured;
                if (dsp::exactly (f, spec.highHz)) atHigh = measured;

                line << juce::String (f >= 1000.0 ? f / 1000.0 : f, f >= 1000.0 ? 1 : 0) << (f >= 1000.0 ? "k" : "") << ": " << juce::String (measured, 1) << "  ";
            }

            std::printf ("    %-8s %s\n", spec.name, line.toRawUTF8());
            check (std::abs (atLow + 3.0) < 0.5 && std::abs (atHigh + 3.0) < 0.5 && worst < 0.5,
                   juce::String (spec.name) + ": " + db (atLow, 2) + " at " + juce::String (spec.lowHz, 0) + " Hz and " + db (atHigh, 2) + " at "
                       + juce::String (spec.highHz / 1000.0, 0) + " kHz (data: -3 dB), the design curve within " + db (worst, 2));
        }

        // Wow & flutter, measured as a meter does (IEC 60386): the speed of a 3150 Hz tone, weighted
        const double seconds = quick ? 12.0 : 24.0;
        auto speedRun = [&] (dsp::Deck deck, double wow, double flutter, int generations)
        {
            const auto t = sine ((int) (seconds * fs), fs, 3150.0, dsp::alignmentRmsDbfs - 6.0);
            auto p = cassetteOnly (dsp::TapeType::typeI, 0.0, deck);
            p.tape.wow = wow;
            p.tape.flutter = flutter;
            p.tape.generations = generations;
            const auto r = runEngine (t, t, fs, p);
            return speedStats (speedOf (r.L, fs), fs, (int) (2.0 * fs), (int) r.L.size() - (int) (0.1 * fs));
        };

        for (auto deck : decks)
        {
            const auto s = speedRun (deck, 0.0, 0.0, 1);
            const double spec = dsp::deckSpec (deck).wowFlutterWrms;
            check (std::abs (s.weightedRms / spec - 1.0) < 0.1, juce::String (dsp::deckSpec (deck).name) + ": wow & flutter " + juce::String (100.0 * s.weightedRms, 3)
                                                                   + " % WRMS (data " + juce::String (100.0 * spec, 3) + " %, within 10 %)");
        }

        {
            const auto one = speedRun (dsp::Deck::home, 0.0, 0.0, 1), three = speedRun (dsp::Deck::home, 0.0, 0.0, 3);
            check (std::abs (three.weightedRms / one.weightedRms / std::sqrt (3.0) - 1.0) < 0.15,
                   "a 3rd generation adds two more transports: " + juce::String (100.0 * three.weightedRms, 3) + " % WRMS, "
                       + juce::String (three.weightedRms / one.weightedRms, 2) + " times the original (square root of 3: 1.73, within 15 %)");
        }

        {
            const auto base = speedRun (dsp::Deck::studio, 0.0, 0.0, 1), wow = speedRun (dsp::Deck::studio, 0.2, 0.0, 1);
            const double target = dsp::TapeTuning::wowDeviation (0.2);
            check (wow.wowPeak > 0.5 * target && wow.wowPeak < 1.25 * target && base.wowPeak < 0.25 * target,
                   "WOW 20 %: slow speed deviation " + juce::String (100 * wow.wowPeak, 3) + " % peak (design " + juce::String (100 * target, 3)
                       + " %; without it " + juce::String (100 * base.wowPeak, 3) + " %)");

            const auto flutter = speedRun (dsp::Deck::studio, 0.0, 0.5, 1);
            const double expected = dsp::TapeStage::weightedRms (0.0, dsp::TapeStage::deckFlutterDeviation (dsp::Deck::studio) + dsp::TapeTuning::flutterDeviation (0.5));
            check (std::abs (flutter.weightedRms / expected - 1.0) < 0.1, "FLUTTER 50 % on the studio deck: " + juce::String (100.0 * flutter.weightedRms, 3)
                                                                             + " % WRMS (design " + juce::String (100.0 * expected, 3) + " %)");
        }

        // How far the delay moves: the largest offset, its design bound and what the delay holds
        struct Transport
        {
            double wow = 0.0, flutter = 0.0, peakOffset = 0.0, room = 0.0;
            double bound() const { return dsp::WowFlutter::wowSpan() * wow + dsp::WowFlutter::flutterSpan() * flutter; }
        };

        auto transport = [&] (double wow, double flutter, bool low, int generations = 1, dsp::Deck deck = dsp::Deck::portable)
        {
            const auto t = sine ((int) (8 * fs), fs, 3150.0, -24.0);
            auto p = cassetteOnly (dsp::TapeType::typeI, -6.0, deck);
            p.tape.wow = wow;
            p.tape.flutter = flutter;
            p.tape.generations = generations;
            p.lowLatency = low;
            Transport res;
            runEngine (t, t, fs, p, 512, {}, nullptr, [&res] (dsp::Engine& e)
            {
                auto& st = e.tape.stage;
                res.wow = st.getWowDeviation();
                res.flutter = st.getFlutterDeviation();
                res.peakOffset = st.takePeakOffset();
                res.room = (st.getDelaySamples() - 4) / st.getSampleRate();
            });
            return res;
        };

        auto ms = [] (double seconds, int decimals = 2) { return juce::String (1000.0 * seconds, decimals) + " ms"; };

        const auto full = transport (1.0, 1.0, false);
        check (full.bound() < full.room && full.peakOffset <= full.bound(), "portable deck, wow and flutter 100 %: the delay moves at most " + ms (full.bound())
                                                                                + " (reached " + ms (full.peakOffset) + ") of the " + ms (full.room) + " it holds");

        // Low latency: a 1.5 ms delay. The wow is limited softly to what it can hold; below the knee
        // (70 % of the limit) it is untouched.
        const auto small = transport (0.2, 0.0, false), lowSmall = transport (0.2, 0.0, true);
        check (dsp::exactly (lowSmall.wow, small.wow), "low latency, wow 20 %: unchanged (" + juce::String (100 * lowSmall.wow, 3) + " % peak)");

        const auto lowFull = transport (1.0, 1.0, true);
        check (lowFull.wow < 0.006 && lowFull.bound() < lowFull.room && lowFull.peakOffset <= lowFull.bound(),
               "low latency, wow and flutter 100 %: the wow is limited to " + juce::String (100 * lowFull.wow, 2) + " %; the delay moves at most "
                   + ms (lowFull.bound(), 3) + " (reached " + ms (lowFull.peakOffset, 3) + ") of the " + ms (lowFull.room, 3) + " it holds");

        // The limit is what the delay holds after the flutter (the deck's own and the control's), so it
        // depends on both: the steadier the deck and the less flutter, the more wow fits.
        {
            juce::String limits;
            double lowest = 1.0, highest = 0.0;
            bool held = true;

            for (const auto deck : { dsp::Deck::studio, dsp::Deck::home, dsp::Deck::portable })
            {
                limits << "  " << dsp::deckSpec (deck).name << ":";

                for (const double fl : { 0.0, 1.0 })
                {
                    const auto r = transport (1.0, fl, true, 1, deck);
                    lowest = std::min (lowest, r.wow);
                    highest = std::max (highest, r.wow);
                    held = held && r.bound() < r.room && r.peakOffset <= r.bound();
                    limits << " " << juce::String (100 * r.wow, 2) << " %" << (fl > 0.0 ? "" : " /");
                }
            }

            std::printf ("    low latency, wow 100 %%, flutter 0 / 100 %%:%s\n", limits.toRawUTF8());
            check (held && lowest > 0.003 && highest < 0.005,
                   "low latency, wow 100 %: limited to " + juce::String (100 * lowest, 2) + " - " + juce::String (100 * highest, 2)
                       + " % peak by the deck and the flutter, and the delay holds it every time");
        }

        // Copies: every generation adds a transport. They run independently, so together they move the
        // delay by about the square root of their number times one of them; each one's wow is limited so
        // that this fits.
        const auto copies = transport (1.0, 1.0, false, 5);
        const double together = std::sqrt (5.0) * copies.bound();
        check (copies.wow < full.wow && together < copies.room && std::sqrt (5.0) * copies.wow > full.wow,
               "5th generation, wow 100 %: each transport's wow is limited to " + juce::String (100 * copies.wow, 2) + " %, so the five (the square root of 5 times one: "
                   + ms (together) + ") fit the " + ms (copies.room) + " the delay holds, and together they still sway more than one transport at "
                   + juce::String (100 * full.wow, 2) + " %");
    }

    //==========================================================================
    std::printf ("\n10. Azimuth, wear and generations\n");
    {
        const int n = (int) fs;

        // Azimuth: the loss across the track (a sinc) and the time offset between the tracks
        {
            double worst = 0.0;
            juce::String line;

            for (double arcmin : { 5.0, 10.0, 15.0 })
                for (double f : { 5000.0, 10000.0 })
                {
                    const auto t = sine (n, fs, f, dsp::alignmentRmsDbfs - 30.0);
                    auto p = cassetteOnly();
                    const double flat = rmsDb (runEngine (t, t, fs, p).L, n / 2, n / 2 - 1);
                    p.tape.azimuthArcmin = arcmin;
                    const double tilted = rmsDb (runEngine (t, t, fs, p).L, n / 2, n / 2 - 1) - flat;
                    const double expected = dsp::TapeStage::azimuthLossDb (arcmin, f);
                    worst = std::max (worst, std::abs (tilted - expected));
                    line << juce::String (arcmin, 0) << "' " << juce::String (f / 1000.0, 0) << "k: " << juce::String (tilted, 2) << " (" << juce::String (expected, 2) << ")  ";
                }

            std::printf ("    azimuth loss, measured (formula)  %s\n", line.toRawUTF8());
            check (worst < 0.5, "azimuth error 5 - 15': the treble loss follows sin(x)/x with x = pi w tan(theta) / lambda, w = 0.6 mm (within " + db (worst, 2) + ")");

            // The offset between the tracks. The azimuth wanders by 0.5' RMS, slowly, so a larger angle and
            // a few seconds of tone.
            const int len = 5 * n, from = n, span = 4 * n - 1;
            const auto t = sine (len, fs, 2000.0, dsp::alignmentRmsDbfs - 20.0);
            auto p = cassetteOnly();
            p.tape.azimuthArcmin = 20.0;
            const auto r = runEngine (t, t, fs, p);
            const auto pl = tonePhasor (r.L, 2000.0, fs, from, span), pr = tonePhasor (r.R, 2000.0, fs, from, span);
            const double dt = std::arg (pr / pl) / (dsp::twoPi * 2000.0);
            const double expectedDt = dsp::TapeStage::azimuthDelaySeconds (20.0);
            check (std::abs (dt / expectedDt - 1.0) < 0.05, "azimuth +20': the left track lags the right by " + juce::String (1.0e6 * dt, 1)
                                                               + " us (d tan(theta) / v with d = 0.9 mm: " + juce::String (1.0e6 * expectedDt, 1) + " us)");

            // Summed to mono, the offset cancels the frequency whose half period it is
            const double null = 0.5 / expectedDt;
            const auto tn = sine (len, fs, null, dsp::alignmentRmsDbfs - 20.0);
            const auto rn = runEngine (tn, tn, fs, p);
            Vec mono (rn.L.size());

            for (size_t i = 0; i < mono.size(); ++i)
                mono[i] = 0.5f * (rn.L[i] + rn.R[i]);

            const double dip = rmsDb (mono, from, span) - rmsDb (rn.L, from, span);
            check (dip < -20.0, "azimuth +20', summed to mono: " + juce::String (null / 1000.0, 2) + " kHz falls " + db (dip, 1) + " (a comb filter)");
        }

        // Wear: the spacing loss of the model against the exact formula, then the tape in the engine
        {
            double worst = 0.0;

            for (double spacing : { 0.1e-6, 0.5e-6, 2.0e-6 })
                for (double f = 50.0; f < 20000.0; f *= 1.05)
                {
                    const double exact = dsp::TapeStage::spacingLossDb (spacing, f);

                    if (exact < -12.0)
                        break;

                    const double fc = dsp::TapeStage::spacingCutoffHz (spacing);
                    const double model = -10.0 * std::log10 (1.0 + (f / fc) * (f / fc));
                    worst = std::max (worst, std::abs (model - exact));
                }

            check (worst < 0.7, "spacing loss 54.6 d / lambda dB (Wallace) as a first-order lowpass: within " + db (worst, 2) + " down to -12 dB");

            const int len = (int) ((quick ? 20.0 : 30.0) * fs);
            const auto t = sine (len, fs, 10000.0, dsp::alignmentRmsDbfs - 30.0);
            auto p = cassetteOnly();
            const auto clean = runEngine (t, t, fs, p);
            p.tape.wear = 1.0;
            const auto worn = runEngine (t, t, fs, p);
            const int win = (int) (0.01 * fs);
            std::vector<double> levels;

            for (int s = (int) fs; s + win < len - (int) (0.1 * fs); s += win)
                levels.push_back (rmsDb (worn.L, s, win) - rmsDb (clean.L, s, win));

            auto sorted = levels;
            std::sort (sorted.begin(), sorted.end());
            const double median = sorted[sorted.size() / 2];
            int events = 0;
            bool inside = false;

            for (const double l : levels)
            {
                const bool down = l < median - 3.0;
                events += down && ! inside ? 1 : 0;
                inside = down;
            }

            const double rate = events / (levels.size() * 0.01);
            const double expected = dsp::TapeStage::spacingLossDb (dsp::TapeTuning::maxWearSpacing, 10000.0);
            check (std::abs (median - expected) < 1.0 && rate > 1.0 && rate < 3.0,
                   "WEAR 100 %: 10 kHz " + db (median, 1) + " (0.5 um spacing: " + db (expected, 1) + "), and " + juce::String (rate, 1)
                       + " dropouts a second deeper than 3 dB (design: 2 a second)");
        }

        // Generations: each copy is another record/replay pass
        {
            const auto& home = dsp::deckSpec (dsp::Deck::home);
            const auto k = sine (n, fs, 1000.0, dsp::alignmentRmsDbfs - 30.0), t = sine (n, fs, home.highHz, dsp::alignmentRmsDbfs - 30.0);
            auto p = cassetteOnly (dsp::TapeType::typeI, 0.0, dsp::Deck::home);
            p.tape.generations = 3;
            const double top = rmsDb (runEngine (t, t, fs, p).L, n / 2, n / 2 - 1) - rmsDb (runEngine (k, k, fs, p).L, n / 2, n / 2 - 1);
            check (std::abs (top + 9.0) < 1.0, "3rd generation on the home deck: " + db (top, 2) + " at " + juce::String (home.highHz / 1000.0, 0)
                                                   + " kHz (three passes of -3 dB)");

            const auto silence = Vec ((size_t) (2 * fs), 0.0f);
            p.tape.hissDb = -60.0;
            p.tape.generations = 1;
            const double one = rmsDb (runEngine (silence, silence, fs, p).L, (int) fs / 2);
            p.tape.generations = 3;
            const double three = rmsDb (runEngine (silence, silence, fs, p).L, (int) fs / 2);
            check (three - one > 3.0 && three - one < 10.0 * std::log10 (3.0) + 0.2,
                   "3rd generation: the hiss grows by " + db (three - one, 2) + " (three tapes' hiss, the older ones duller: up to 4.8 dB)");
        }

        // The Langevin function against the textbook form (and its series near 0, where the textbook form
        // cancels)
        {
            double worstL = 0.0, worstD = 0.0;

            for (double x = -40.0; x <= 40.0; x += 0.0137)
            {
                double l, d;

                if (std::abs (x) < 0.1)
                {
                    const double x2 = x * x;
                    l = x * (1.0 / 3.0 - x2 * (1.0 / 45.0 - x2 * (2.0 / 945.0 - x2 * (1.0 / 4725.0 - x2 * 2.0 / 93555.0))));
                    d = 1.0 / 3.0 - x2 * (1.0 / 15.0 - x2 * (2.0 / 189.0 - x2 * (1.0 / 675.0 - x2 * 2.0 / 10395.0)));
                }
                else
                {
                    l = 1.0 / std::tanh (x) - 1.0 / x;
                    d = 1.0 / (x * x) - 1.0 / (std::sinh (x) * std::sinh (x));
                }

                worstL = std::max (worstL, std::abs (dsp::Hysteresis::langevin (x) - l));
                worstD = std::max (worstD, std::abs (dsp::Hysteresis::langevinDeriv (x) - d));
            }

            check (worstL < 1.0e-12 && worstD < 1.0e-12, "the Langevin function coth x - 1/x and its derivative (series below 0.1, one exponential above): within "
                                                             + juce::String (worstL, 15) + " and " + juce::String (worstD, 15) + " of the textbook form");
        }

        // The hysteresis solver (adaptive steps) against a solution with steps of 0.002 in field
        {
            double worstM = 0.0, worstF1 = 0.0, worstH3 = 0.0;
            dsp::Hysteresis::Params p;
            p.c = dsp::TapeStage::reversibility (0.0);

            for (double amp : { 0.5, 1.5, 4.0, 15.0, 60.0 })
                for (double perCycle : { 12.8, 19.2, 48.0, 192.0 })
                {
                    dsp::Hysteresis model;
                    double m = 0.0, hPrev = 0.0;
                    const int n = (int) std::lround (6.0 * perCycle), from = (int) std::lround (4.0 * perCycle);
                    std::complex<double> a1, a3, r1, r3;

                    for (int i = 0; i < n; ++i)
                    {
                        const double ph = dsp::twoPi * (i + 1) / perCycle, h = amp * std::sin (ph);
                        const double y = model.process (h, p);
                        const double dh = h - hPrev, delta = dh > 0.0 ? 1.0 : -1.0;
                        const int steps = std::max (1, (int) std::ceil (std::abs (dh) / 0.002));
                        const double d = dh / steps;

                        for (int k = 0; k < steps; ++k)
                        {
                            const double hh = hPrev + k * d;
                            const double k1 = dsp::Hysteresis::slope (m, hh, delta, p);
                            const double k2 = dsp::Hysteresis::slope (m + 0.5 * d * k1, hh + 0.5 * d, delta, p);
                            const double k3 = dsp::Hysteresis::slope (m + 0.5 * d * k2, hh + 0.5 * d, delta, p);
                            const double k4 = dsp::Hysteresis::slope (m + d * k3, hh + d, delta, p);
                            m += d * (k1 + 2.0 * k2 + 2.0 * k3 + k4) / 6.0;
                        }

                        hPrev = h;

                        if (i >= from)
                        {
                            worstM = std::max (worstM, std::abs (y - m));
                            a1 += y * std::polar (1.0, -ph);
                            a3 += y * std::polar (1.0, -3.0 * ph);
                            r1 += m * std::polar (1.0, -ph);
                            r3 += m * std::polar (1.0, -3.0 * ph);
                        }
                    }

                    worstF1 = std::max (worstF1, std::abs (dsp::gainToDb (std::abs (a1) / std::abs (r1))));
                    worstH3 = std::max (worstH3, std::abs ((std::abs (a3) / std::abs (a1)) / (std::abs (r3) / std::abs (r1)) - 1.0));
                }

            check (worstM < 1.0e-3 && worstF1 < 0.001 && worstH3 < 0.001,
                   "the hysteresis solver, sines of 0.5 - 60 times the curve's width at 12.8 - 192 samples a cycle: within " + juce::String (worstM, 5)
                       + " of the saturation of a solution with steps of 0.002, the fundamental within " + db (worstF1, 4) + ", the 3rd harmonic within "
                       + juce::String (100.0 * worstH3, 3) + " %");
        }
    }

    //==========================================================================
    std::printf ("\n11. Robustness and repeatability\n");
    {
        const auto x = musicLike ((int) (2 * fs), fs, 13, -14.0);
        dsp::EngineParams p;
        p.tape.driveDb = 8.0;
        p.tape.wow = 0.3;
        p.tape.flutter = 0.3;
        p.tape.hissDb = -70.0;
        p.tape.wear = 0.6;
        p.tape.azimuthArcmin = -12.0;
        p.tape.generations = 2;
        p.codec.bitrateKbps = 64.0;
        p.codec.jitter = 0.5;
        p.codec.packetLoss = 0.1;
        p.emphasis.lowDb = 4.0;
        p.emphasis.highDb = -3.0;
        const auto fixed = runEngine (x, x, fs, p, 512);
        const auto random = runEngine (x, x, fs, p, 0);
        check (maxDiff (fixed.L, random.L) == 0.0 && maxDiff (fixed.R, random.R) == 0.0, "random block sizes (1 - 1500) give exactly the same output as blocks of 512 (everything on)");

        auto wild = [] (int pos, dsp::EngineParams& q)
        {
            const int step = pos / 2400;
            q.tape.type = (dsp::TapeType) (step % dsp::numTapeTypes);
            q.tape.deck = (dsp::Deck) ((step / 2) % dsp::numDecks);
            q.tape.generations = 1 + (step / 3) % 5;
            q.chain = (step / 5) % dsp::numChainOrders;
            q.codec.blockIndex = step % 5;
            q.tapeOn = (step % 7) != 0;
            q.codecOn = (step % 11) != 0;
            q.tape.driveDb = (step * 7) % 36 - 12.0;
            q.tape.bias = ((step * 3) % 21) / 10.0 - 1.0;
            q.tape.wear = ((step * 13) % 11) / 10.0;
            q.tape.azimuthArcmin = (step * 17) % 61 - 30.0;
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
    std::printf ("\n12. Changing the order, the record level meter and the stereo image\n");
    {
        // A new order while a tone plays: a crossfade through the aligned original, never a click
        {
            const auto t = sine ((int) (1.5 * fs), fs, 440.0, dsp::alignmentRmsDbfs);
            const dsp::EngineParams p;   // both sections on
            const auto r = runEngine (t, t, fs, p, 256, [] (int pos, dsp::EngineParams& q) { q.chain = pos < 24000 ? 0 : (pos < 48000 ? 1 : 0); });
            double steady = 0.0, during = 0.0;

            for (size_t i = 1; i < r.L.size(); ++i)
            {
                const double d = std::abs ((double) r.L[i] - r.L[i - 1]);
                (i < 20000 ? steady : during) = std::max (i < 20000 ? steady : during, d);
            }

            check (during < 1.5 * steady, "two order changes while a tone plays: largest step between samples " + juce::String (during, 4)
                                              + " (steady tone " + juce::String (steady, 4) + "): no click");
        }

        // The record level meter, through the engine: what goes to the tape, 0 dB = 200 nWb/m
        {
            struct Reading { double vu = 0.0, peakDb = 0.0; };

            auto readMeter = [&] (const dsp::EngineParams& p, double toneDbfs)
            {
                const auto t = sine ((int) fs, fs, 997.0, toneDbfs);
                Vec l = t, r = t;
                dsp::Engine e;
                e.setParams (p);
                e.prepare (fs, 512, 2);

                for (int pos = 0; pos < (int) l.size(); pos += 512)
                {
                    float* ch[2] = { l.data() + pos, r.data() + pos };
                    e.process (ch, 2, std::min (512, (int) l.size() - pos));
                }

                std::array<double, 2> mean {}, peaks {};
                e.tape.recordLevel.take (mean);
                e.tape.recordLevel.takePeaks (peaks);
                return Reading { dsp::gainToDb (mean[0], -99.0), dsp::gainToDb (peaks[0]) };
            };

            auto calibratedTo = [] (dsp::EngineParams p, double dbfs) { p.calibrationDbfs = dbfs; return p; };
            const auto at0 = readMeter (cassetteOnly(), dsp::alignmentRmsDbfs);
            const auto at6 = readMeter (cassetteOnly (dsp::TapeType::typeI, 6.0), dsp::alignmentRmsDbfs);
            const auto cal14 = readMeter (calibratedTo (cassetteOnly(), -14.0), -14.0);
            check (std::abs (at0.vu) < 0.05 && std::abs (at0.peakDb) < 0.05 && std::abs (at6.vu - 6.0) < 0.05 && std::abs (at6.peakDb - 6.0) < 0.05,
                   "record level: the reference tone reads " + db (at0.vu, 2) + " (peaks " + db (at0.peakDb, 2) + ") at REC LEVEL 0 dB and "
                       + db (at6.vu, 2) + " (peaks " + db (at6.peakDb, 2) + ") at +6 dB");
            check (std::abs (cal14.vu) < 0.05, "calibrated to -14 dBFS, a tone at -14 dBFS reads " + db (cal14.vu, 2) + " on the record level meter");
        }

        // The codec's stereo image: the side (L - R) against the middle (L + R), before and after it
        auto coded = [&] (const Vec& left, const Vec& right, double kbps, bool joint, bool removed = false)
        {
            auto p = codecOnly (kbps);
            p.codec.jointStereo = joint;
            p.codec.listenRemoved = removed;
            return runEngine (left, right, fs, p);
        };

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

        const auto musicL = musicLike ((int) (2 * fs), fs, 31, -16.0), musicR0 = musicLike ((int) (2 * fs), fs, 32, -16.0);
        Vec musicR (musicL.size());

        for (size_t i = 0; i < musicR.size(); ++i)
            musicR[i] = 0.7f * musicL[i] + 0.3f * musicR0[i];   // stereo with a common middle, like a mix

        {
            // A mono signal: the side is coded as nothing
            const auto joint = coded (musicL, musicL, 64.0, true), separate = coded (musicL, musicL, 64.0, false);
            check (sideToMidDb (joint.L, joint.R) < -200.0 && sideToMidDb (separate.L, separate.R) < -200.0,
                   "mono in at 64 kbit/s: the output has no side at all, with joint stereo and without");
        }

        {
            // Stereo: how wide the image is after the codec, at a few bit rates. A narrow mix (most of it
            // in the middle) and a wide one.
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
                        const auto r = coded (musicL, right, kbps, joint);
                        line << juce::String (kbps, 0) << ": " << db (sideToMidDb (r.L, r.R) - sideToMidDb (musicL, right)) << "   ";
                    }

                    std::printf ("    side relative to the middle %s in; change through the codec, %s: %s\n",
                                 db (sideToMidDb (musicL, right)).toRawUTF8(), joint ? "joint stereo" : "left/right  ", line.toRawUTF8());
                }
            }
        }

        {
            // What the codec removes differs more between the channels than the music does
            const auto r = coded (musicL, musicR, 64.0, true, true);
            const double removedSide = sideToMidDb (r.L, r.R), musicSide = sideToMidDb (musicL, musicR);
            check (removedSide > musicSide + 6.0, "LISTEN on REMOVED at 64 kbit/s: what is removed is wider than the music (side "
                                                      + db (removedSide) + " relative to its middle, the music's " + db (musicSide) + ")");
        }
    }

    //==========================================================================
    std::printf ("\n13. Calibration and emphasis\n");
    {
        const int n = (int) fs;
        auto calibrated = [] (dsp::EngineParams p, double dbfs) { p.calibrationDbfs = dbfs; return p; };

        // Calibration: a tone at the calibrated 0 dB level behaves exactly as the reference tone does at
        // -18 dBFS: the same distortion, the same level relative to its input.
        {
            double worstThd = 0.0, worstLevel = 0.0;
            juce::String line;
            const std::pair<const char*, dsp::EngineParams> cases[] = { { "Type I +8 dB", cassetteOnly (dsp::TapeType::typeI, 8.0) },
                                                                        { "Type IV +8 dB", cassetteOnly (dsp::TapeType::typeIV, 8.0) } };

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

            std::printf ("    0 dB tone, at -18 dBFS and at the calibrated level  %s\n", line.toRawUTF8());
            check (worstThd < 0.01 && worstLevel < 0.01,
                   "calibration -24 to -8 dBFS: the tone at 0 dB distorts as at -18 dBFS (THD within " + db (worstThd, 3)
                       + ") and keeps its level (within " + db (worstLevel, 3) + ")");

            // The hiss is given in dBFS and stays there
            auto hissAt = [&] (double cal)
            {
                auto p = calibrated (cassetteOnly(), cal);
                p.tape.hissDb = -60.0;
                const auto silence = Vec ((size_t) n, 0.0f);
                return rmsDb (runEngine (silence, silence, fs, p).L, n / 2, n / 2 - 1);
            };

            const double hiss18 = hissAt (-18.0), hiss10 = hissAt (-10.0);
            check (std::abs (hiss18 - hiss10) < 0.1,
                   "hiss -60 dBFS: " + db (hiss18, 2) + "FS at -18 calibration, " + db (hiss10, 2) + "FS at -10 (it stays in dBFS)");
        }

        // Emphasis: shelves before the cassette, their exact inverse after it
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

            // Around the cassette. Where the tape is linear (a low level) the response stays flat, and the
            // reference frequency (1 kHz) keeps its level at any level.
            {
                const auto base = cassetteOnly();
                const dsp::EngineParams shapes[] = { emphasised (base, 12.0, 120.0, 12.0, 4000.0), emphasised (base, -12.0, 300.0, -12.0, 2000.0) };
                double worstLow = 0.0, worstTone = 0.0;

                for (double f : { 60.0, 1000.0, 8000.0 })
                {
                    const auto t = sine (n, fs, f, -60.0);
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

                check (worstLow < 0.05, "at -60 dBFS (60 Hz, 1 kHz, 8 kHz) any emphasis leaves the cassette's response flat (within " + db (worstLow, 3) + ")");
                check (worstTone < 0.01, "a 1 kHz tone at -18 and -6 dBFS keeps its level with any emphasis (within " + db (worstTone, 4) + ")");
            }

            // What it is for: the boosted frequencies saturate first
            {
                const auto t = sine (n, fs, 100.0, -18.0);
                const auto base = cassetteOnly (dsp::TapeType::typeI, 6.0);
                const double thdFlat = thd (runEngine (t, t, fs, base).L, 100.0, fs, n / 2, n / 2 - 1);
                const double thdUp = thd (runEngine (t, t, fs, emphasised (base, 6.0, 300.0, 0.0, 4000.0)).L, 100.0, fs, n / 2, n / 2 - 1);
                const double thdDown = thd (runEngine (t, t, fs, emphasised (base, -6.0, 300.0, 0.0, 4000.0)).L, 100.0, fs, n / 2, n / 2 - 1);
                std::printf ("    Type I at REC LEVEL +6 dB, 100 Hz at -18 dBFS: THD %.2f %% with LOW -6 dB, %.2f %% flat, %.2f %% with LOW +6 dB (300 Hz)\n",
                             100.0 * thdDown, 100.0 * thdFlat, 100.0 * thdUp);
                check (thdUp > 1.6 * thdFlat && thdDown < thdFlat / 1.6, "LOW +6 dB drives the bass harder into the tape, LOW -6 dB spares it");

                const auto hf = sine (n, fs, 6000.0, -12.0);
                const auto tape = cassetteOnly();
                const double hfFlat = rmsDb (runEngine (hf, hf, fs, tape).L, n / 2, n / 2 - 1);
                const double hfUp = rmsDb (runEngine (hf, hf, fs, emphasised (tape, 0.0, 120.0, 6.0, 3000.0)).L, n / 2, n / 2 - 1);
                std::printf ("    Type I at REC LEVEL 0 dB, 6 kHz at -12 dBFS: %+.2f dB with HIGH +6 dB (3 kHz) compared with flat\n", hfUp - hfFlat);
                check (hfUp < hfFlat - 0.3, "HIGH +6 dB saturates the tape's treble sooner: a hot 6 kHz tone comes out " + db (hfFlat - hfUp, 2) + " lower");

                // As with a noise reduction's pre-emphasis: a high boost before the tape, a cut after it, less hiss
                auto hiss = [&] (double highDb)
                {
                    auto p = emphasised (cassetteOnly(), 0.0, 120.0, highDb, 3000.0);
                    p.tape.hissDb = -60.0;
                    const auto silence = Vec ((size_t) n, 0.0f);
                    return rmsDb (runEngine (silence, silence, fs, p).L, n / 2, n / 2 - 1);
                };

                const double hissFlat = hiss (0.0), hissUp = hiss (6.0);
                check (hissUp < hissFlat - 2.0, "the hiss follows the emphasis: " + db (hissFlat, 1) + "FS flat, " + db (hissUp, 1) + "FS with HIGH +6 dB (3 kHz)");
            }
        }
    }

    //==========================================================================
    std::printf ("\n14. Processing load (one core, stereo)\n");
    {
        auto loadOf = [&] (double rate, const dsp::EngineParams& p)
        {
            const auto x = musicLike ((int) (rate * (quick ? 4 : 10)), rate, 14, -14.0);
            const auto t0 = std::chrono::steady_clock::now();
            const auto r = runEngine (x, x, rate, p);
            const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
            juce::ignoreUnused (r);
            return 100.0 * secs / ((double) x.size() / rate);
        };

        dsp::EngineParams everything;
        everything.tape.wow = 0.2;
        everything.tape.flutter = 0.2;
        everything.tape.hissDb = -70.0;

        for (double rate : { 44100.0, 48000.0, 96000.0 })
        {
            const double load = loadOf (rate, everything);
            check (load < 30.0, juce::String (rate / 1000.0, 1) + " kHz, both sections on: " + juce::String (load, 1) + " % of real time");
        }

        auto heaviest = everything;
        heaviest.tape.generations = dsp::TapeStage::maxGenerations;
        heaviest.tape.wear = 1.0;
        heaviest.tape.azimuthArcmin = 30.0;
        heaviest.emphasis.lowDb = 6.0;
        heaviest.emphasis.highDb = 6.0;
        const double load = loadOf (48000.0, heaviest);
        check (load < 30.0, "48.0 kHz, the 5th generation with wear, azimuth error and emphasis: " + juce::String (load, 1) + " % of real time");
    }

    //==========================================================================
    std::printf ("\n15. Listening examples\n");
    {
        const auto m = musicLike ((int) (6 * fs), fs, 15, -16.0);
        auto write = [&] (const char* name, const dsp::EngineParams& p)
        {
            const auto r = runEngine (m, m, fs, p);
            writeWav (outDir.getChildFile (name), r.L, r.R, fs);
        };

        writeWav (outDir.getChildFile ("00-original.wav"), m, m, fs);
        write ("01-codec-48k.wav", codecOnly (48.0, 4));
        auto removed = codecOnly (48.0, 4);
        removed.codec.listenRemoved = true;
        write ("02-codec-48k-removed.wav", removed);

        auto walkman = cassetteOnly (dsp::TapeType::typeI, 3.0, dsp::Deck::portable);
        walkman.tape.hissDb = -62.0;
        walkman.tape.wow = 0.15;
        write ("03-cassette-type-I-portable.wav", walkman);

        auto metal = cassetteOnly (dsp::TapeType::typeIV, 6.0, dsp::Deck::studio);
        metal.tape.hissDb = -72.0;
        write ("04-cassette-type-IV-studio.wav", metal);

        auto copy = cassetteOnly (dsp::TapeType::typeI, 0.0, dsp::Deck::home);
        copy.tape.generations = 3;
        copy.tape.wear = 0.6;
        copy.tape.azimuthArcmin = 8.0;
        copy.tape.hissDb = -64.0;
        write ("05-cassette-3rd-generation-worn.wav", copy);

        dsp::EngineParams both;
        both.tape.driveDb = 3.0;
        both.tape.hissDb = -66.0;
        both.codec.bitrateKbps = 96.0;
        write ("06-cassette-then-codec.wav", both);
        std::printf ("  written to %s\n", outDir.getFullPathName().toRawUTF8());
    }

    std::printf ("\n%s: %d failure(s)\n", failures == 0 ? "ALL PASSED" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}
