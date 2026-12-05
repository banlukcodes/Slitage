#include "TapeModel.h"

#include <mutex>

namespace slitage::dsp
{
namespace
{
    const std::array<TapeSpeedSpec, numTapeSpeeds> speeds {{
        //  name          ips    tauHF     tauLF     lossF3   bump Hz  dB   Q     dip Hz   dB   low cut
        { "1 7/8 ips",   1.875, 120.0e-6, 3180.0e-6, 12000.0,  70.0, 2.5, 1.0,  160.0, -1.0, 25.0 },   // cassette, IEC type I
        { "3 3/4 ips",   3.75,   90.0e-6, 3180.0e-6, 13000.0,  22.0, 2.5, 1.0,   50.0, -1.0, 12.0 },   // NAB
        { "7 1/2 ips",   7.5,    70.0e-6,    0.0,    16000.0,  28.0, 2.2, 1.1,   64.0, -0.9, 10.0 },   // IEC 1
        { "15 ips",     15.0,    35.0e-6,    0.0,    22000.0,  52.0, 1.8, 1.2,  115.0, -0.8, 12.0 },   // IEC 1 (CCIR)
        { "30 ips",     30.0,    17.5e-6,    0.0,    28000.0, 100.0, 1.3, 1.3,  220.0, -0.6, 22.0 },   // AES
    }};

    // The transport's speed variations. Wow: reel and capstan eccentricities (below ~2 Hz). Flutter:
    // capstan, pinch roller, idlers.
    constexpr std::array<double, 3> wowBankFreq { { 0.42, 0.87, 1.63 } }, wowBankWeight { { 1.0, 0.55, 0.30 } };
    constexpr std::array<double, 4> flutterBankFreq { { 6.3, 10.9, 17.2, 31.0 } }, flutterBankWeight { { 1.0, 0.5, 0.35, 0.2 } };

    /** The largest delay offset (s) of a bank per unit of peak speed deviation: each component
        contributes deviation * weight / sum of weights / (2 pi f) at most (see WowFlutter::next). */
    template <size_t N>
    double bankSpan (const std::array<double, N>& freq, const std::array<double, N>& weight) noexcept
    {
        double sum = 0.0, span = 0.0;

        for (const double w : weight)
            sum += w;

        for (size_t i = 0; i < N; ++i)
            span += weight[i] / sum / (twoPi * freq[i]);

        return span;
    }

    /** x below 70 % of the limit unchanged, above it a smooth approach to the limit. */
    double softLimit (double x, double limit) noexcept
    {
        const double knee = 0.7 * limit;

        if (x <= knee)
            return x;

        const double room = limit - knee;
        return knee + room * std::tanh ((x - knee) / room);
    }

    constexpr double maxHfBoost = 7.94;   // the record amplifier's equalisation is limited to +18 dB
    constexpr double maxLfCut = 7.94;     // ... and the low-frequency cut to -18 dB

    constexpr double lossQ = 0.62;

    /** x = f / f0 where a lowpass with quality q is 3 dB down. */
    double lowpassMinus3dB (double q)
    {
        double lo = 0.05, hi = 5.0;

        for (int i = 0; i < 60; ++i)
        {
            const double x = 0.5 * (lo + hi), x2 = x * x;
            const double mag2 = 1.0 / ((1.0 - x2) * (1.0 - x2) + x2 / (q * q));

            if (mag2 > 0.5) lo = x;
            else            hi = x;
        }

        return 0.5 * (lo + hi);
    }

    double tiltDb (const TapeSpeedSpec& s, double bias)
    {
        // Over-bias erases short wavelengths (less treble); under-bias leaves more of them.
        // Standard alignment practice over-biases until 10 kHz drops ~3 dB at 15 ips.
        const double speedScale = std::sqrt (15.0 / s.ips);
        const double db = bias >= 0.0 ? -4.0 * bias * speedScale : 2.0 * (-bias) * speedScale;
        return std::clamp (db, -12.0, 5.0);
    }

    //==============================================================================
    /** Level compensation and THD of the alignment tone, simulated once with the full model. */
    class ToneTable
    {
    public:
        static constexpr double driveMin = -24.0, driveStep = 3.0;
        static constexpr int numDrive = 25;              // -24 ... +48 dB
        static constexpr int numBias = 9;                // -1 ... +1

        static const ToneTable& get()
        {
            static const ToneTable table;
            return table;
        }

        TapeStage::ToneInfo lookup (double driveDb, double bias) const noexcept
        {
            const double dx = std::clamp ((driveDb - driveMin) / driveStep, 0.0, (double) (numDrive - 1) - 1.0e-9);
            const double bx = std::clamp ((bias + 1.0) * 0.5 * (numBias - 1), 0.0, (double) (numBias - 1) - 1.0e-9);
            const int di = (int) dx, bi = (int) bx;
            const double dt = dx - di, bt = bx - bi;

            auto at = [this] (int d, int b) { return cells[(size_t) (d * numBias + b)]; };
            auto mix = [] (double a, double b, double t) { return a + t * (b - a); };

            const auto c00 = at (di, bi), c10 = at (di + 1, bi), c01 = at (di, bi + 1), c11 = at (di + 1, bi + 1);

            // Interpolate the compensation in dB, the THD linearly
            const double compDb = mix (mix (gainToDb (c00.comp), gainToDb (c10.comp), dt), mix (gainToDb (c01.comp), gainToDb (c11.comp), dt), bt);
            const double thd = mix (mix (c00.thd, c10.thd, dt), mix (c01.thd, c11.thd, dt), bt);
            return { dbToGain (compDb), thd };
        }

    private:
        ToneTable()
        {
            cells.resize ((size_t) (numDrive * numBias));

            for (int d = 0; d < numDrive; ++d)
                for (int b = 0; b < numBias; ++b)
                    cells[(size_t) (d * numBias + b)] = simulate (driveMin + driveStep * d, -1.0 + 2.0 * b / (numBias - 1));
        }

        static TapeStage::ToneInfo simulate (double driveDb, double bias)
        {
            constexpr int perCycle = 64, cycles = 5, measured = 2;
            Hysteresis hyst;
            Hysteresis::Params p;
            p.c = TapeStage::reversibility (bias);
            const double amp = TapeTuning::inputScale * dbToGain (driveDb) * alignmentPeak();
            std::array<double, perCycle * measured> m {};

            for (int i = 0; i < perCycle * cycles; ++i)
            {
                const double y = hyst.process (amp * std::sin (twoPi * (i + 1) / perCycle), p);
                const int k = i - perCycle * (cycles - measured);

                if (k >= 0)
                    m[(size_t) k] = y;
            }

            // DFT of the measured cycles: harmonics 1..10
            std::array<double, 11> mag {};
            double mean = 0.0;

            for (auto v : m)
                mean += v;

            mean /= (double) m.size();
            double rms = 0.0;

            for (auto v : m)
                rms += (v - mean) * (v - mean);

            rms = std::sqrt (rms / (double) m.size());

            for (int hn = 1; hn <= 10; ++hn)
            {
                double re = 0.0, im = 0.0;

                for (size_t i = 0; i < m.size(); ++i)
                {
                    const double ph = twoPi * hn * measured * (double) (i + 1) / (double) m.size();
                    re += m[i] * std::cos (ph);
                    im += m[i] * std::sin (ph);
                }

                mag[(size_t) hn] = std::hypot (re, im);
            }

            double harm = 0.0;

            for (int hn = 2; hn <= 10; ++hn)
                harm += mag[(size_t) hn] * mag[(size_t) hn];

            const double alignRms = alignmentPeak() / std::sqrt (2.0);
            return { rms > 1.0e-12 ? alignRms / rms : 1.0, mag[1] > 0.0 ? std::sqrt (harm) / mag[1] : 0.0 };
        }

        std::vector<TapeStage::ToneInfo> cells;
    };
}

const TapeSpeedSpec& tapeSpeedSpec (TapeSpeed s) noexcept
{
    return speeds[(size_t) std::clamp ((int) s, 0, numTapeSpeeds - 1)];
}

//==============================================================================
double Hysteresis::langevin (double x) noexcept
{
    const double ax = std::abs (x);

    if (ax < 1.0e-3)  return x / 3.0 - x * x * x / 45.0;
    if (ax > 30.0)    return (x > 0.0 ? 1.0 : -1.0) - 1.0 / x;

    return 1.0 / std::tanh (x) - 1.0 / x;
}

double Hysteresis::langevinDeriv (double x) noexcept
{
    const double ax = std::abs (x);

    if (ax < 1.0e-3)  return 1.0 / 3.0 - x * x / 15.0;
    if (ax > 30.0)    return 1.0 / (x * x);

    const double s = std::sinh (x);
    return 1.0 / (x * x) - 1.0 / (s * s);
}

double Hysteresis::slope (double m, double h, double delta, const Params& p) noexcept
{
    // Effective field and anhysteretic magnetisation
    const double he = h + p.alpha * m;
    const double diff = langevin (he) - m;

    // Irreversible part: only moves towards the anhysteretic curve, in the direction of the field change.
    // Reversible part: c times the slope of the anhysteretic curve.
    const double chiIrr = std::max (0.0, diff * delta) / p.k;
    const double chi = chiIrr + p.c * langevinDeriv (he);
    return chi / std::max (0.05, 1.0 - p.alpha * chi);
}

double Hysteresis::process (double h, const Params& p) noexcept
{
    const double dh = h - hPrev;

    if (exactly (dh, 0.0))
        return m;

    const double delta = dh > 0.0 ? 1.0 : -1.0;
    const int sub = std::min (256, 1 + (int) (std::abs (dh) * 5.0));   // field steps of at most 0.2
    const double d = dh / sub;
    double hh = hPrev;

    for (int s = 0; s < sub; ++s)
    {
        const double k1 = slope (m, hh, delta, p);
        const double k2 = slope (m + 0.5 * d * k1, hh + 0.5 * d, delta, p);
        const double k3 = slope (m + 0.5 * d * k2, hh + 0.5 * d, delta, p);
        const double k4 = slope (m + d * k3, hh + d, delta, p);
        m += d * (k1 + 2.0 * k2 + 2.0 * k3 + k4) / 6.0;
        hh += d;
    }

    hPrev = h;

    if (! std::isfinite (m))
        m = 0.0;

    m = std::clamp (m, -1.5, 1.5);
    return m;
}

//==============================================================================
void WowFlutter::prepare (double sampleRate, uint64_t seed)
{
    fs = sampleRate;
    rng.setSeed (seed);

    wowWeightSum = flutterWeightSum = 0.0;

    for (size_t i = 0; i < wow.size(); ++i)
    {
        wow[i].freq = wowBankFreq[i];
        wow[i].weight = wowBankWeight[i];
        wowWeightSum += wowBankWeight[i];
    }

    for (size_t i = 0; i < flutter.size(); ++i)
    {
        flutter[i].freq = flutterBankFreq[i];
        flutter[i].weight = flutterBankWeight[i];
        flutterWeightSum += flutterBankWeight[i];
    }

    // The frequencies wander slowly (updated every 32 samples): AR(1) with unit variance
    const double updateRate = fs / 32.0;
    wanderCoeff = std::exp (-1.0 / (1.5 * updateRate));
    wanderGain = std::sqrt (1.0 - wanderCoeff * wanderCoeff);
    reset();
}


void WowFlutter::reset()
{
    double ph = 0.3;

    for (auto& o : wow)     { o.phase = ph; o.wander = 0.0; ph += 2.1; }
    for (auto& o : flutter) { o.phase = ph; o.wander = 0.0; ph += 1.7; }

    counter = 0;
}

double WowFlutter::next (double wowDeviation, double flutterDeviation) noexcept
{
    const bool updateWander = (counter++ & 31) == 0;
    double d = 0.0;

    // y(t) = x(t - D(t)) has the speed factor 1 - dD/dt. With D = p / w * sin(w t) each
    // component contributes a peak deviation p, so the shares p add up to the setting.
    auto run = [&] (auto& bank, double deviation, double weightSum)
    {
        for (auto& o : bank)
        {
            if (updateWander)
                o.wander = wanderCoeff * o.wander + wanderGain * rng.gaussian();

            const double f = o.freq * (1.0 + 0.12 * o.wander);
            o.phase += twoPi * f / fs;

            if (o.phase > twoPi)
                o.phase -= twoPi;

            if (deviation > 0.0)
                d += deviation * o.weight / weightSum / (twoPi * o.freq) * std::sin (o.phase);
        }
    };

    run (wow, wowDeviation, wowWeightSum);
    run (flutter, flutterDeviation, flutterWeightSum);
    return d;
}

double WowFlutter::wowSpan() noexcept       { return bankSpan (wowBankFreq, wowBankWeight); }
double WowFlutter::flutterSpan() noexcept   { return bankSpan (flutterBankFreq, flutterBankWeight); }

//==============================================================================
double TapeStage::reversibility (double bias) noexcept
{
    const double b = std::clamp (bias, -1.0, 1.0);
    return b >= 0.0 ? TapeTuning::cNominal + (TapeTuning::cOver - TapeTuning::cNominal) * b
                    : TapeTuning::cNominal + (TapeTuning::cNominal - TapeTuning::cUnder) * b;
}

TapeStage::ToneInfo TapeStage::toneInfo (double driveDb, double bias) noexcept
{
    return ToneTable::get().lookup (driveDb, bias);
}

double TapeStage::preEmphasisDb (TapeSpeed speed, double f)
{
    const auto& s = tapeSpeedSpec (speed);
    const double w = twoPi * f;
    const std::complex<double> jw (0.0, w);
    auto H = (1.0 + jw * s.tauHF) / (1.0 + jw * s.tauHF / maxHfBoost);

    if (s.tauLF > 0.0)
        H *= (1.0 / maxLfCut + jw * s.tauLF) / (1.0 + jw * s.tauLF);

    return gainToDb (std::abs (H));
}

TapeStage::Filters TapeStage::designFilters (TapeSpeed speed, double bias, double rate)
{
    const auto& s = tapeSpeedSpec (speed);
    Filters f;

    // Record equalisation (pre-emphasis) and its exact inverse on playback, so the linear response is
    // flat but the treble reaches the magnetic layer boosted and saturates first.
    auto hf = design::timeConstantShelf (rate, s.tauHF, s.tauHF / maxHfBoost);

    if (s.tauLF > 0.0)
    {
        const auto lf = design::firstOrder (rate, 1.0 / maxLfCut, s.tauLF, 1.0, s.tauLF, 1.0 / (twoPi * s.tauLF));
        f.pre = BiquadCoeffs::cascadeFirstOrder (lf, hf);
    }
    else
    {
        f.pre = hf;
    }

    f.de = f.pre.inverse();

    // Reproduce losses (spacing and gap loss grow with f / tape speed), head bump and contour
    f.loss = design::lowpass (rate, s.lossF3 / lowpassMinus3dB (lossQ), lossQ);
    f.tilt = design::highShelf (rate, 10000.0, 0.7, tiltDb (s, bias));
    f.bump = design::peak (rate, s.bumpHz, s.bumpQ, s.bumpDb);
    f.dip = design::peak (rate, s.dipHz, 1.4, s.dipDb);
    f.lowCut = design::highpass (rate, s.lowCutHz, 0.7071);

    // Unity gain at 1 kHz, the reference frequency of the alignment tone
    const auto at1k = f.loss.response (1000.0, rate) * f.tilt.response (1000.0, rate) * f.bump.response (1000.0, rate)
                    * f.dip.response (1000.0, rate) * f.lowCut.response (1000.0, rate);
    f.norm = 1.0 / std::max (1.0e-6, std::abs (at1k));
    return f;
}

double TapeStage::reproduceResponseDb (TapeSpeed speed, double bias, double f)
{
    constexpr double rate = 192000.0;
    const auto fl = designFilters (speed, bias, rate);
    const auto H = fl.loss.response (f, rate) * fl.tilt.response (f, rate) * fl.bump.response (f, rate)
                 * fl.dip.response (f, rate) * fl.lowCut.response (f, rate) * fl.norm;
    return gainToDb (std::abs (H));
}

void TapeStage::computeLoop (double driveDb, double bias, std::vector<float>& hOut, std::vector<float>& mOut, int points)
{
    Hysteresis hyst;
    Hysteresis::Params p;
    p.c = reversibility (bias);
    const double amp = TapeTuning::inputScale * dbToGain (driveDb) * alignmentPeak();
    hOut.resize ((size_t) points);
    mOut.resize ((size_t) points);

    for (int cycle = 0; cycle < 3; ++cycle)
        for (int i = 0; i < points; ++i)
        {
            const double h = amp * std::sin (twoPi * (i + 1) / points);
            const double m = hyst.process (h, p);

            if (cycle == 2)
            {
                hOut[(size_t) i] = (float) h;
                mOut[(size_t) i] = (float) m;
            }
        }
}

//==============================================================================
void TapeStage::prepare (double sampleRate, double baseSampleRate, int)
{
    fs = sampleRate;
    baseRate = baseSampleRate;

    // The delay centre is a whole number of base-rate samples, so the reported latency is exact. The
    // line is long enough for the normal centre; low latency uses the start of it.
    const int factor = std::max (1, (int) std::lround (fs / baseRate));
    fullDelay = (int) std::lround (TapeTuning::delaySeconds * baseRate) * factor;
    lowDelay = (int) std::lround (TapeTuning::lowLatencyDelaySeconds * baseRate) * factor;
    delaySamples = lowLatency ? lowDelay : fullDelay;
    delaySize = 2 * fullDelay + 8;

    for (auto& c : ch)
        c.delay.assign ((size_t) delaySize, 0.0f);

    ch[0].noise.setSeed (0x51A7A6E1ull);
    ch[1].noise.setSeed (0xB0B0CAFEull);
    wf.prepare (fs, 0x7A9E5EEDull);

    for (auto* s : { &sH, &sComp, &sC, &sHiss, &sWow, &sFlutter })
        s->setTime (0.03, fs);

    peakDecay = std::exp (-1.0 / (0.3 * fs));
    ToneTable::get();   // build the shared table now, not on the audio thread

    needsDesign = true;
    setSettings (settings);
    reset();
}

void TapeStage::reset()
{
    for (auto& c : ch)
    {
        c.hyst.reset();

        for (auto* s : { &c.pre, &c.de, &c.loss, &c.tilt, &c.bump, &c.dip, &c.lowCut })
            s->reset();

        std::fill (c.delay.begin(), c.delay.end(), 0.0f);
    }

    wf.reset();
    writePos = 0;
    sH.reset (target.hScale);
    sComp.reset (target.comp);
    sC.reset (target.c);
    sHiss.reset (target.hiss);
    sWow.reset (target.wow);
    sFlutter.reset (target.flutter);
    rmsAcc = peakH = 0.0;
    accCount = 0;
    stageActive = false;
}

void TapeStage::setLowLatency (bool low) noexcept
{
    if (low == lowLatency)
        return;

    lowLatency = low;
    setSettings (settings);   // the wow limit

    if (delaySize > 0)
    {
        delaySamples = low ? lowDelay : fullDelay;

        for (auto& c : ch)
            std::fill (c.delay.begin(), c.delay.end(), 0.0f);

        writePos = 0;
        sWow.reset (target.wow);
    }
}

void TapeStage::setSettings (const TapeSettings& s) noexcept
{
    const bool speedChanged = s.speed != settings.speed;
    const bool biasChanged = std::abs (s.bias - settings.bias) > 1.0e-9;
    settings = s;

    if (speedChanged || biasChanged || needsDesign)
    {
        filters = designFilters (s.speed, s.bias, fs);

        if (speedChanged || needsDesign)
        {
            for (auto& c : ch)
            {
                c.hyst.reset();

                for (auto* st : { &c.pre, &c.de, &c.loss, &c.tilt, &c.bump, &c.dip, &c.lowCut })
                    st->reset();
            }
        }

        // Hiss calibration: white noise on the tape through the reproduce chain, band-limited to the
        // base rate's Nyquist frequency by the down-sampling.
        double power = 0.0;
        constexpr int points = 192;
        const double fTop = 0.5 * baseRate;

        for (int i = 0; i < points; ++i)
        {
            const double f = (i + 0.5) * fTop / points;
            const auto H = filters.de.response (f, fs) * filters.loss.response (f, fs) * filters.tilt.response (f, fs)
                         * filters.bump.response (f, fs) * filters.dip.response (f, fs) * filters.lowCut.response (f, fs) * filters.norm;
            power += std::norm (H);
        }

        noisePathGain = std::sqrt (power / points * fTop / (0.5 * fs));
        needsDesign = false;
    }

    const double preAt1k = preEmphasisDb (s.speed, 1000.0);
    const auto tone = toneInfo (s.driveDb + preAt1k, s.bias);
    const auto tone0 = toneInfo (preAt1k, s.bias);

    // Calibration: a tone at the calibrated level magnetises the tape as the alignment tone does at
    // -18 dBFS, and the output comes back up by the same amount.
    const double cal = dbToGain (-s.calibrationDb);
    target.hScale = TapeTuning::inputScale * dbToGain (s.driveDb) * cal;
    target.comp = tone.comp * dbToGain (preAt1k) / cal;
    target.c = reversibility (s.bias);

    // The hiss level is set for drive 0 dB; recording hotter lowers it relative to the music, as on real tape.
    // It is given in dBFS, so it does not follow the calibration.
    const double comp0 = tone0.comp * dbToGain (preAt1k);
    target.hiss = s.hissDb <= -119.0 ? 0.0 : dbToGain (s.hissDb) / (comp0 * noisePathGain) * cal;

    target.flutter = TapeTuning::flutterDeviation (s.flutter);
    target.wow = TapeTuning::wowDeviation (s.wow);

    // In low-latency mode the delay is short: the wow is limited to what it can hold, so the offset
    // never reaches the end of the delay (the flutter always fits).
    if (lowLatency && delaySize > 0)
    {
        const double room = 0.95 * (double) (lowDelay - 4) / fs - WowFlutter::flutterSpan() * target.flutter;
        target.wow = softLimit (target.wow, std::max (0.0, room) / WowFlutter::wowSpan());
    }
}

void TapeStage::process (float* const* data, int numChannels, int numSamples, const float* wetRamp) noexcept
{
    numChannels = std::min (numChannels, 2);

    // When the stage has been fully off, skip the magnetic model and start it fresh when it comes back.
    const bool activeNow = wetRamp == nullptr || wetRamp[0] > 0.0f || wetRamp[numSamples - 1] > 0.0f;

    if (activeNow && ! stageActive)
    {
        for (auto& c : ch)
        {
            c.hyst.reset();

            for (auto* st : { &c.pre, &c.de, &c.loss, &c.tilt, &c.bump, &c.dip, &c.lowCut })
                st->reset();
        }

        sH.reset (target.hScale);
        sComp.reset (target.comp);
        sC.reset (target.c);
    }

    stageActive = activeNow;

    Hysteresis::Params p;
    const auto& f = filters;
    const double maxOffset = (double) (delaySamples - 4) / fs;

    for (int i = 0; i < numSamples; ++i)
    {
        const double wet = wetRamp != nullptr ? (double) wetRamp[i] : 1.0;
        const double hs = sH.next (target.hScale);
        const double cp = sComp.next (target.comp);
        p.c = sC.next (target.c);
        const double hissGain = sHiss.next (target.hiss);

        // The transport only wobbles while the stage is on, otherwise this is a plain delay.
        const double unclamped = wf.next (sWow.next (target.wow) * wet, sFlutter.next (target.flutter) * wet);
        peakOffset = std::max (peakOffset, std::abs (unclamped));
        const double offset = std::clamp (unclamped, -maxOffset, maxOffset);
        double readPos = (double) writePos - ((double) delaySamples + offset * fs);

        if (readPos < 0.0)
            readPos += delaySize;

        const int i1 = (int) readPos;
        const double t = readPos - i1;

        for (int c = 0; c < numChannels; ++c)
        {
            auto& st = ch[(size_t) c];
            const double x = data[c][i];
            double mixed = x;

            if (stageActive)
            {
                const double h = st.pre.process (f.pre, x) * hs;
                const double m = st.hyst.process (h, p);
                double y = m;

                if (hissGain > 0.0)
                    y += hissGain * st.noise.gaussian();

                y *= cp;
                y = st.de.process (f.de, y);
                y = st.loss.process (f.loss, y);
                y = st.tilt.process (f.tilt, y);
                y = st.bump.process (f.bump, y);
                y = st.dip.process (f.dip, y);
                y = st.lowCut.process (f.lowCut, y) * f.norm;

                if (! std::isfinite (y))
                {
                    st.hyst.reset();
                    y = 0.0;
                }

                mixed = x + wet * (y - x);
                peakH = std::max (std::abs (h), peakH * peakDecay);
            }

            rmsAcc += x * x;

            // Wow & flutter: modulated delay with cubic (Hermite) interpolation
            auto* buf = st.delay.data();
            buf[writePos] = (float) mixed;

            auto at = [buf, this] (int k) { k %= delaySize; if (k < 0) k += delaySize; return (double) buf[k]; };
            double out;

            if (exactly (t, 0.0))
            {
                out = at (i1);
            }
            else
            {
                const double y0 = at (i1 - 1), y1 = at (i1), y2 = at (i1 + 1), y3 = at (i1 + 2);
                const double c1 = 0.5 * (y2 - y0);
                const double c2 = y0 - 2.5 * y1 + 2.0 * y2 - 0.5 * y3;
                const double c3 = 0.5 * (y3 - y0) + 1.5 * (y1 - y2);
                out = ((c3 * t + c2) * t + c1) * t + y1;
            }

            data[c][i] = (float) out;
        }

        if (++writePos >= delaySize)
            writePos = 0;
    }

    accCount += numSamples;

    if (accCount > (int) (fs * 0.05))
    {
        const double ms = rmsAcc / (double) std::max (1, accCount * numChannels);
        const float db = (float) powerToDb (ms, -120.0);
        shownRmsDb += (db - shownRmsDb) * 0.3f;   // ~300 ms
        meter.inputRmsDb.store (shownRmsDb, std::memory_order_relaxed);
        meter.peakField.store ((float) peakH, std::memory_order_relaxed);
        rmsAcc = 0.0;
        accCount = 0;
    }
}
} // namespace slitage::dsp
