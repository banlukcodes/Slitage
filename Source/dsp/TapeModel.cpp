#include "TapeModel.h"

namespace slitage::dsp
{
namespace
{
    // Calibrated with Tests/DspTests --calibrate (fieldScale, recordTau) to the MOL and SOL targets.
    const std::array<TapeTypeSpec, numTapeTypes> types {{
        //  name       material   replay     MOL   SOL    fieldScale  recordTau
        { "Type I",  "ferric", 120.0e-6, 4.6, -9.3, 5.03005, 219.140e-6 },
        { "Type II", "chrome",  70.0e-6, 5.4, -9.9, 4.56444, 261.450e-6 },
        { "Type IV", "metal",   70.0e-6, 9.7, -7.0, 2.68841, 323.486e-6 },
    }};

    const std::array<DeckSpec, numDecks> decks {{
        { "Studio",   20.0, 20000.0, 0.00035 },
        { "Home",     30.0, 15000.0, 0.0006 },
        { "Portable", 40.0, 11000.0, 0.003 },
    }};

    // The head bump of the replay head at 1 7/8 ips (contour effect) and the ripple above it
    constexpr double bumpHz = 70.0, bumpDb = 2.5, bumpQ = 1.0, dipHz = 160.0, dipDb = -1.0, dipQ = 1.4;
    constexpr double lossQ = 0.62;

    // The transport's speed variations. Wow: the hubs and the pinch roller (below 2 Hz). Flutter: the
    // capstan (about 6 Hz for a 2.5 mm capstan at 4.76 cm/s), idlers and the motor.
    constexpr std::array<double, 3> wowBankFreq { { 0.42, 0.87, 1.63 } }, wowBankWeight { { 1.0, 0.55, 0.30 } };
    constexpr std::array<double, 4> flutterBankFreq { { 6.3, 10.9, 17.2, 31.0 } }, flutterBankWeight { { 1.0, 0.5, 0.35, 0.2 } };

    template <size_t N>
    double weightSum (const std::array<double, N>& weight) noexcept
    {
        double s = 0.0;

        for (const double w : weight)
            s += w;

        return s;
    }

    /** The largest delay offset (s) of a bank per unit of peak speed deviation: each component
        contributes deviation * share / (2 pi f) at most (see WowFlutter::next). */
    template <size_t N>
    double bankSpan (const std::array<double, N>& freq, const std::array<double, N>& weight) noexcept
    {
        const double sum = weightSum (weight);
        double span = 0.0;

        for (size_t i = 0; i < N; ++i)
            span += weight[i] / sum / (twoPi * freq[i]);

        return span;
    }

    /** Weighted RMS speed deviation of a bank per unit of peak deviation: each component is a sine with
        peak deviation share, at its frequency's weighting. */
    template <size_t N>
    double bankWeightedRms (const std::array<double, N>& freq, const std::array<double, N>& weight) noexcept
    {
        const double sum = weightSum (weight);
        double power = 0.0;

        for (size_t i = 0; i < N; ++i)
        {
            const double a = WowFlutter::weighting (freq[i]) * weight[i] / sum;
            power += 0.5 * a * a;
        }

        return std::sqrt (power);
    }

    /** x below 70 % of the limit unchanged, above it a smooth approach to the limit. */
    double softLimit (double x, double limit) noexcept
    {
        if (! (limit > 0.0))
            return 0.0;

        const double knee = 0.7 * limit;

        if (x <= knee)
            return x;

        const double room = limit - knee;
        return knee + room * std::tanh ((x - knee) / room);
    }

    double softLimitSigned (double x, double limit) noexcept
    {
        return x >= 0.0 ? softLimit (x, limit) : -softLimit (-x, limit);
    }

    double tiltDb (double bias)
    {
        // Over-bias erases short wavelengths (less treble); under-bias leaves more of them. At 1 7/8 ips
        // the wavelengths are short, so the treble follows the bias strongly.
        const double speedScale = std::sqrt (15.0 / 1.875);
        const double db = bias >= 0.0 ? -4.0 * bias * speedScale : 2.0 * (-bias) * speedScale;
        return std::clamp (db, -12.0, 5.0);
    }

    double tanArcmin (double arcmin) noexcept   { return std::tan (arcmin * pi / (180.0 * 60.0)); }

    /** How far the transports may move the delay, beyond what the azimuth needs: the time offset between
        the tracks and the moving average's delay at the largest azimuth (with the wander). */
    double azimuthMarginSeconds() noexcept
    {
        const double theta = TapeTuning::maxAzimuthArcmin + 5.0 * TapeTuning::azimuthWanderArcmin;
        const double t = tanArcmin (theta);
        return 0.5 * (TapeTuning::trackPitch + TapeTuning::trackWidth) * t / TapeTuning::speed;
    }

    //==============================================================================
    /** Level compensation and THD of the reference tone, simulated once with the full model.

        The table holds the harmonics of the tone on the tape. The replay equalisation takes back the
        record equalisation's treble lift, so it passes a harmonic at k kHz less than the 1 kHz tone, by
        the lift at k kHz over the lift at 1 kHz (8 dB for the 3rd harmonic of a Type I tape). The
        compensation is worked out from the harmonics as they come out of the replay, for each tape type:
        counted on the tape, the harmonics of a saturated tone would make it come out up to 0.4 dB too
        low at REC LEVEL +24 dB. */
    class ToneTable
    {
    public:
        static constexpr double driveMin = -48.0, driveStep = 3.0;
        static constexpr int numDrive = 37;              // -48 ... +60 dB
        static constexpr int numBias = 9;                // -1 ... +1
        static constexpr int numHarmonics = 16;          // the fundamental and 15 harmonics

        /** Amplitudes of the fundamental ([0]) and the harmonics, or how much the replay passes each. */
        using Harmonics = std::array<double, numHarmonics>;

        static const ToneTable& get()
        {
            static const ToneTable table;
            return table;
        }

        /** driveDb: the level of the tone on the tape, the record equalisation and the type's field scale included. */
        TapeStage::ToneInfo lookup (TapeType type, double driveDb, double bias) const noexcept
        {
            const double dx = std::clamp ((driveDb - driveMin) / driveStep, 0.0, (double) (numDrive - 1) - 1.0e-9);
            const double bx = std::clamp ((bias + 1.0) * 0.5 * (numBias - 1), 0.0, (double) (numBias - 1) - 1.0e-9);
            const int di = (int) dx, bi = (int) bx;
            const double dt = dx - di, bt = bx - bi;
            const auto& weight = replayWeights[(size_t) std::clamp ((int) type, 0, numTapeTypes - 1)];

            // The compensation (dB) and the THD of the tone as the replay gives it back
            auto at = [this, &weight] (int d, int b)
            {
                const auto& h = cells[(size_t) (d * numBias + b)];
                double power = 0.0, harmonics = 0.0;

                for (size_t k = 0; k < h.size(); ++k)
                {
                    const double a = h[k] * weight[k];
                    power += 0.5 * a * a;

                    if (k > 0)
                        harmonics += a * a;
                }

                const double alignRms = alignmentPeak() / std::sqrt (2.0);
                return std::pair { power > 1.0e-24 ? gainToDb (alignRms / std::sqrt (power)) : 0.0,
                                   h[0] > 0.0 ? std::sqrt (harmonics) / h[0] : 0.0 };
            };

            auto mix = [] (double a, double b, double t) { return a + t * (b - a); };

            // Along the drive a cubic (Catmull-Rom) through four cells: the compensation bends between the
            // 3 dB steps, and a straight line through two of them misses it by up to 0.08 dB.
            auto alongDrive = [&] (int b, double& compDb, double& thd)
            {
                const auto c0 = at (std::max (0, di - 1), b), c1 = at (di, b), c2 = at (di + 1, b), c3 = at (std::min (numDrive - 1, di + 2), b);
                const double p0 = c0.first, p1 = c1.first, p2 = c2.first, p3 = c3.first;
                compDb = p1 + 0.5 * dt * (p2 - p0 + dt * (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3 + dt * (3.0 * (p1 - p2) + p3 - p0)));
                thd = mix (c1.second, c2.second, dt);
            };

            double comp0 = 0.0, thd0 = 0.0, comp1 = 0.0, thd1 = 0.0;
            alongDrive (bi, comp0, thd0);
            alongDrive (bi + 1, comp1, thd1);

            // ... and across the bias a straight line
            return { dbToGain (mix (comp0, comp1, bt)), mix (thd0, thd1, bt) };
        }

    private:
        ToneTable()
        {
            cells.resize ((size_t) (numDrive * numBias));

            for (int d = 0; d < numDrive; ++d)
                for (int b = 0; b < numBias; ++b)
                    cells[(size_t) (d * numBias + b)] = simulate (driveMin + driveStep * d, -1.0 + 2.0 * b / (numBias - 1));

            for (int t = 0; t < numTapeTypes; ++t)
            {
                const double at1k = TapeStage::recordEqualisationDb ((TapeType) t, 1000.0);

                for (size_t k = 0; k < (size_t) numHarmonics; ++k)
                    replayWeights[(size_t) t][k] = dbToGain (at1k - TapeStage::recordEqualisationDb ((TapeType) t, 1000.0 * (double) (k + 1)));
            }
        }

        /** The tone's harmonics on the tape, amplitudes in the units of the input. */
        static Harmonics simulate (double driveDb, double bias)
        {
            constexpr int perCycle = 64, cycles = 5, measured = 2;
            Hysteresis hyst;
            Hysteresis::Params p;
            p.c = TapeStage::reversibility (bias);
            const double amp = TapeTuning::tableScale * dbToGain (driveDb) * alignmentPeak();
            std::array<double, perCycle * measured> m {};

            for (int i = 0; i < perCycle * cycles; ++i)
            {
                const double y = hyst.process (amp * std::sin (twoPi * (i + 1) / perCycle), p);
                const int k = i - perCycle * (cycles - measured);

                if (k >= 0)
                    m[(size_t) k] = y;
            }

            // DFT of the measured cycles
            Harmonics h {};

            for (size_t hn = 1; hn <= h.size(); ++hn)
            {
                double re = 0.0, im = 0.0;

                for (size_t i = 0; i < m.size(); ++i)
                {
                    const double ph = twoPi * (double) hn * measured * (double) (i + 1) / (double) m.size();
                    re += m[i] * std::cos (ph);
                    im += m[i] * std::sin (ph);
                }

                h[hn - 1] = 2.0 * std::hypot (re, im) / (double) m.size();
            }

            return h;
        }

        std::vector<Harmonics> cells;
        std::array<Harmonics, numTapeTypes> replayWeights {};
    };

    /** Langevin function L(x) = coth x - 1/x and its derivative: their series below |x| = 0.1 (where the
        closed form cancels), one exponential and two divisions above. */
    inline void langevinBoth (double x, double& l, double& d) noexcept
    {
        const double ax = std::abs (x);

        if (ax < 0.1)
        {
            const double x2 = x * x;
            l = x * (1.0 / 3.0 - x2 * (1.0 / 45.0 - x2 * (2.0 / 945.0 - x2 * (1.0 / 4725.0 - x2 * (2.0 / 93555.0)))));
            d = 1.0 / 3.0 - x2 * (1.0 / 15.0 - x2 * (2.0 / 189.0 - x2 * (1.0 / 675.0 - x2 * (2.0 / 10395.0))));
            return;
        }

        if (ax > 30.0)
        {
            const double inv = 1.0 / x;
            l = (x > 0.0 ? 1.0 : -1.0) - inv;
            d = inv * inv;
            return;
        }

        // With E = exp(-2|x|): coth|x| = (1 + E) / (1 - E) and 1 / sinh^2 |x| = 4 E / (1 - E)^2
        const double e = std::exp (-2.0 * ax);
        const double r = 1.0 / (1.0 - e), inv = 1.0 / ax;
        const double la = (1.0 + e) * r - inv;
        l = x > 0.0 ? la : -la;
        d = inv * inv - 4.0 * e * r * r;
    }

    /** The longest delay the spacing's lowpass is compensated for: full wear and the deepest dropout. */
    double spacingDelayMarginSeconds() noexcept
    {
        const double spacing = TapeTuning::maxWearSpacing + TapeTuning::dropoutMaxSpacing;
        return 1.0 / (twoPi * TapeTuning::spacingCutoff * TapeTuning::speed / (twoPi * spacing));
    }

    /** Beyond 50 times the curve's width the tape is 98 % saturated: fields further out are limited
        softly to 100 (the magnetisation changes by less than 1 %), which bounds the solver's work. */
    inline double limitField (double h) noexcept
    {
        constexpr double knee = 50.0, room = 50.0;
        const double a = std::abs (h);
        return a <= knee ? h : std::copysign (knee + room * std::tanh ((a - knee) / room), h);
    }
}

const TapeTypeSpec& tapeTypeSpec (TapeType t) noexcept
{
    return types[(size_t) std::clamp ((int) t, 0, numTapeTypes - 1)];
}

const DeckSpec& deckSpec (Deck d) noexcept
{
    return decks[(size_t) std::clamp ((int) d, 0, numDecks - 1)];
}

//==============================================================================
double Hysteresis::langevin (double x) noexcept
{
    double l, d;
    langevinBoth (x, l, d);
    return l;
}

double Hysteresis::langevinDeriv (double x) noexcept
{
    double l, d;
    langevinBoth (x, l, d);
    return d;
}

namespace
{
    inline double slopeOf (double m, double h, double delta, double alpha, double invK, double c) noexcept
    {
        // Effective field and anhysteretic magnetisation
        const double he = h + alpha * m;
        double l, dl;
        langevinBoth (he, l, dl);
        const double diff = l - m;

        // Irreversible part: only moves towards the anhysteretic curve, in the direction of the field change.
        // Reversible part: c times the slope of the anhysteretic curve.
        const double chiIrr = std::max (0.0, diff * delta) * invK;
        const double chi = chiIrr + c * dl;
        return chi / std::max (0.05, 1.0 - alpha * chi);
    }

    /** The solver's walk from one field to the next: steps of at most 0.2 near zero field and a tenth of
        the field further out (towards zero, a tenth of where the step ends); a step that would leave less
        than a quarter of itself takes the rest. A swing from -100 to +100 takes about 100 steps; at most 128.
        On the way it sums the area under the magnetisation, for its mean over the sample. */
    struct Walk
    {
        double hh, left, delta, length, area = 0.0;
        int steps = 0;

        Walk (double from, double to) noexcept
            : hh (from), left (std::abs (to - from)), delta (to - from > 0.0 ? 1.0 : -1.0), length (left) {}

        bool done() const noexcept   { return ! (left > 0.0); }

        /** Takes one 4th-order Runge-Kutta step from the magnetisation m and returns the new one. */
        double step (double m, double alpha, double invK, double c) noexcept
        {
            const double a = std::abs (hh);
            double d = std::max (0.2, hh * delta < 0.0 ? a / 11.0 : 0.1 * a);

            if (steps == 127 || left < 1.25 * d)
                d = left;

            const double sd = delta * d;
            const double k1 = slopeOf (m, hh, delta, alpha, invK, c);
            const double k2 = slopeOf (m + 0.5 * sd * k1, hh + 0.5 * sd, delta, alpha, invK, c);
            const double k3 = slopeOf (m + 0.5 * sd * k2, hh + 0.5 * sd, delta, alpha, invK, c);
            const double k4 = slopeOf (m + sd * k3, hh + sd, delta, alpha, invK, c);
            const double next = m + sd * (k1 + 2.0 * k2 + 2.0 * k3 + k4) / 6.0;

            // The area under the cubic through both ends with the slopes k1 and (nearly) k4 there
            area += d * (0.5 * (m + next) + sd * (k1 - k4) / 12.0);
            hh += sd;
            left -= d;
            ++steps;
            return next;
        }

        /** The magnetisation's mean over the sample, given where it ended. */
        double mean (double end) const noexcept
        {
            const double v = length > 0.0 ? area / length : end;
            return std::isfinite (v) ? std::clamp (v, -1.5, 1.5) : end;
        }
    };

    inline double finishMagnetisation (double m) noexcept
    {
        return std::isfinite (m) ? std::clamp (m, -1.5, 1.5) : 0.0;
    }
}

double Hysteresis::slope (double m, double h, double delta, const Params& p) noexcept
{
    return slopeOf (m, h, delta, p.alpha, 1.0 / p.k, p.c);
}

double Hysteresis::process (double h, const Params& p) noexcept
{
    h = std::isfinite (h) ? limitField (h) : 0.0;
    const double alpha = p.alpha, invK = 1.0 / p.k, c = p.c;
    Walk w (hPrev, h);
    double mm = m;

    while (! w.done())
        mm = w.step (mm, alpha, invK, c);

    hPrev = h;
    m = finishMagnetisation (mm);
    mean = w.mean (m);
    return m;
}

void Hysteresis::processPair (Hysteresis& a, double ha, Hysteresis& b, double hb, const Params& p) noexcept
{
    ha = std::isfinite (ha) ? limitField (ha) : 0.0;
    hb = std::isfinite (hb) ? limitField (hb) : 0.0;
    const double alpha = p.alpha, invK = 1.0 / p.k, c = p.c;
    Walk wa (a.hPrev, ha), wb (b.hPrev, hb);
    double ma = a.m, mb = b.m;

    // Both walks a step at a time while both have steps left: two independent chains of arithmetic
    // the processor runs side by side
    while (! wa.done() && ! wb.done())
    {
        ma = wa.step (ma, alpha, invK, c);
        mb = wb.step (mb, alpha, invK, c);
    }

    while (! wa.done())
        ma = wa.step (ma, alpha, invK, c);

    while (! wb.done())
        mb = wb.step (mb, alpha, invK, c);

    a.hPrev = ha;
    b.hPrev = hb;
    a.m = finishMagnetisation (ma);
    b.m = finishMagnetisation (mb);
    a.mean = wa.mean (a.m);
    b.mean = wb.mean (b.m);
}

//==============================================================================
double WowFlutter::weighting (double f) noexcept
{
    if (! (f > 0.0))
        return 0.0;

    constexpr double q = 2.0 / 3.0;
    const double x = f / 4.0, d = q * (x - 1.0 / x);
    return 1.0 / std::sqrt (1.0 + d * d);
}

void WowFlutter::prepare (double sampleRate, uint64_t s)
{
    fs = sampleRate;
    seed = s;

    const double wowSum = weightSum (wowBankWeight), flutterSum = weightSum (flutterBankWeight);

    for (size_t i = 0; i < wow.size(); ++i)
    {
        wow[i].freq = wowBankFreq[i];
        wow[i].share = wowBankWeight[i] / wowSum;
    }

    for (size_t i = 0; i < flutter.size(); ++i)
    {
        flutter[i].freq = flutterBankFreq[i];
        flutter[i].share = flutterBankWeight[i] / flutterSum;
    }

    // The frequencies wander slowly (updated every 32 samples): AR(1) with unit variance
    const double updateRate = fs / 32.0;
    wanderCoeff = std::exp (-1.0 / (1.5 * updateRate));
    wanderGain = std::sqrt (1.0 - wanderCoeff * wanderCoeff);
    reset();
}

void WowFlutter::tune (Osc& o) noexcept
{
    const double w = twoPi * o.freq * (1.0 + 0.12 * o.wander) / fs;
    o.cr = std::cos (w);
    o.ci = std::sin (w);
}

void WowFlutter::reset()
{
    rng.setSeed (seed);

    // Starting phases from the seed, so the transports of the generations do not move together
    Random phases (seed ^ 0x5DEECE66Dull);

    auto start = [this, &phases] (auto& bank)
    {
        for (auto& o : bank)
        {
            const double ph = twoPi * phases.uniform();
            o.re = std::cos (ph);
            o.im = std::sin (ph);
            o.wander = 0.0;
            tune (o);
        }
    };

    start (wow);
    start (flutter);
    counter = 0;
}

double WowFlutter::next (double wowDeviation, double flutterDeviation) noexcept
{
    const bool update = (counter++ & 31) == 0;
    double d = 0.0;

    // y(t) = x(t - D(t)) has the speed factor 1 - dD/dt. With D = p / w * sin(w t) each component
    // contributes a peak deviation p, so the shares p add up to the setting.
    auto run = [&] (auto& bank, double deviation)
    {
        for (auto& o : bank)
        {
            if (update)
            {
                o.wander = wanderCoeff * o.wander + wanderGain * rng.gaussian();

                // keep the phasor on the unit circle
                const double mag = std::sqrt (o.re * o.re + o.im * o.im);
                o.re /= mag;
                o.im /= mag;
                tune (o);
            }

            const double re = o.re * o.cr - o.im * o.ci;
            o.im = o.re * o.ci + o.im * o.cr;
            o.re = re;

            if (deviation > 0.0)
                d += deviation * o.share / (twoPi * o.freq) * o.im;
        }
    };

    run (wow, wowDeviation);
    run (flutter, flutterDeviation);
    return d;
}

double WowFlutter::wowSpan() noexcept               { return bankSpan (wowBankFreq, wowBankWeight); }
double WowFlutter::flutterSpan() noexcept           { return bankSpan (flutterBankFreq, flutterBankWeight); }
double WowFlutter::wowWeightedRms() noexcept        { return bankWeightedRms (wowBankFreq, wowBankWeight); }
double WowFlutter::flutterWeightedRms() noexcept    { return bankWeightedRms (flutterBankFreq, flutterBankWeight); }

//==============================================================================
void Dropouts::prepare (double sampleRate, uint64_t s)
{
    fs = sampleRate;
    seed = s;
    reset();
}

void Dropouts::reset()
{
    rng.setSeed (seed);

    for (auto& e : events)
        e = {};
}

void Dropouts::next (double rate, double& left, double& right) noexcept
{
    left = right = 0.0;

    if (rate > 0.0 && rng.uniform() < rate / fs)
    {
        for (auto& e : events)
        {
            if (e.pos < 1.0)
                continue;

            const double seconds = TapeTuning::dropoutMinSeconds * std::pow (TapeTuning::dropoutMaxSeconds / TapeTuning::dropoutMinSeconds, rng.uniform());
            e.pos = 0.0;
            e.step = 1.0 / (seconds * fs);
            e.depth = TapeTuning::dropoutMinSpacing * std::pow (TapeTuning::dropoutMaxSpacing / TapeTuning::dropoutMinSpacing, rng.uniform());
            e.left = 0.5 + 0.5 * rng.uniform();
            e.right = 0.5 + 0.5 * rng.uniform();
            break;
        }
    }

    for (auto& e : events)
    {
        if (e.pos >= 1.0)
            continue;

        const double s = e.depth * 0.5 * (1.0 - std::cos (twoPi * e.pos));
        left += s * e.left;
        right += s * e.right;
        e.pos += e.step;
    }
}

//==============================================================================
double TapeStage::reversibility (double bias) noexcept
{
    const double b = std::clamp (bias, -1.0, 1.0);
    return b >= 0.0 ? TapeTuning::cNominal + (TapeTuning::cOver - TapeTuning::cNominal) * b
                    : TapeTuning::cNominal + (TapeTuning::cNominal - TapeTuning::cUnder) * b;
}

TapeStage::ToneInfo TapeStage::toneInfo (TapeType type, double driveDb, double bias) noexcept
{
    const auto& t = tapeTypeSpec (type);
    return ToneTable::get().lookup (type, driveDb + recordEqualisationDb (type, 1000.0) + gainToDb (t.fieldScale / TapeTuning::tableScale), bias);
}

double TapeStage::recordEqualisationDb (TapeType type, double f)
{
    const auto& t = tapeTypeSpec (type);
    const std::complex<double> s (0.0, twoPi * f);
    const auto treble = (1.0 + s * t.recordTau) / (1.0 + s * t.recordTau / TapeTuning::maxRecordBoost);
    const auto bass = (1.0 + s * TapeTuning::lowTau) / (1.0 / TapeTuning::maxLowBoost + s * TapeTuning::lowTau);
    return gainToDb (std::abs (treble * bass));
}

double TapeStage::hissShapeDb (TapeType type, double f)
{
    const auto& t = tapeTypeSpec (type);

    auto shape = [&t] (double freq)
    {
        const std::complex<double> s (0.0, twoPi * freq);
        const auto bassCut = (1.0 / TapeTuning::maxLowBoost + s * TapeTuning::lowTau) / (1.0 + s * TapeTuning::lowTau);
        const auto trebleLift = (1.0 + s * t.replayTau) / (1.0 + s * t.replayTau / TapeTuning::maxReplayBoost);
        return std::abs (bassCut * trebleLift);
    };

    return gainToDb (shape (f) / shape (1000.0));
}

namespace
{
    /** One record/replay pass at a low level, without its normalisation: the record and replay
        equalisation cancel, the rest is the deck. The tape's magnetisation is passed on as its mean over
        each sample, which at a low level is the mean of the sample's two ends: cos(pi f / rate), half a
        sample late. */
    std::complex<double> passResponse (const auto& f, double freq, double rate)
    {
        auto H = f.input.response (freq, rate) * f.loss.response (freq, rate) * f.tilt.response (freq, rate)
               * f.bump.response (freq, rate) * f.dip.response (freq, rate) * f.lowCut.response (freq, rate);

        for (const auto& b : f.band)
            H *= b.response (freq, rate);

        return H * std::polar (std::cos (pi * freq / rate), -pi * freq / rate);
    }

    double passResponseDb (const auto& f, double freq, double rate)
    {
        return gainToDb (std::abs (passResponse (f, freq, rate)) * f.norm);
    }

    /** Phase delay of one pass at freq, in samples at rate: how much later its output is in phase with
        its input there. (The low cut's phase leads, so its phase delay is negative where its group delay
        is positive.) */
    double passDelayAt (const auto& f, double freq, double rate)
    {
        return -std::arg (passResponse (f, freq, rate)) / (twoPi * freq) * rate;
    }
}

TapeStage::Filters TapeStage::designFilters (TapeType type, const DeckFit& fit, double bias, double rate)
{
    const auto& t = tapeTypeSpec (type);
    Filters f;

    // The record amplifier's coupling, then its equalisation: the bass lift of the 3180 µs time constant
    // and the treble lift that makes up for the tape's recording losses. The replay takes both back
    // exactly, so the linear response is flat, but bass and treble reach the tape lifted and saturate
    // first.
    f.input = design::firstOrderHighpass (rate, TapeTuning::inputHighpassHz);

    constexpr std::array<double, 4> butterworthQ { { 0.50979558, 0.60134489, 0.89997622, 2.56291545 } };

    for (size_t k = 0; k < f.band.size(); ++k)
        f.band[k] = design::lowpass (rate, TapeTuning::recordBandHz, butterworthQ[k]);

    const auto bassLift = design::firstOrder (rate, 1.0, TapeTuning::lowTau, 1.0 / TapeTuning::maxLowBoost, TapeTuning::lowTau, 1.0 / (twoPi * TapeTuning::lowTau));
    const auto trebleLift = design::timeConstantShelf (rate, t.recordTau, t.recordTau / TapeTuning::maxRecordBoost);
    f.pre = BiquadCoeffs::cascadeFirstOrder (bassLift, trebleLift);
    f.de = f.pre.inverse();

    // The hiss is on the tape: the replay equalisation shapes it, a treble lift above 1 / (2 pi 120 µs)
    // = 1.3 kHz (Type I) or 1 / (2 pi 70 µs) = 2.3 kHz (Types II and IV), and a bass cut below 50 Hz.
    const auto replayTreble = design::timeConstantShelf (rate, t.replayTau, t.replayTau / TapeTuning::maxReplayBoost);
    f.hiss = BiquadCoeffs::cascadeFirstOrder (bassLift.inverse(), replayTreble);

    // The deck: replay losses (spacing, gap), the bias's treble tilt, the head bump, the low cut
    f.loss = design::lowpass (rate, fit.lossHz, lossQ);
    f.tilt = design::highShelf (rate, 10000.0, 0.7, tiltDb (bias));
    f.bump = design::peak (rate, bumpHz, bumpQ, bumpDb);
    f.dip = design::peak (rate, dipHz, dipQ, dipDb);
    f.lowCut = design::highpass (rate, fit.lowCutHz, 0.7071);

    // Unity gain at 1 kHz, the reference frequency. The delay at 3 kHz: there the lowpasses delay
    // nearly as at low frequencies, and the low cut's phase has long settled; it is taken back from the
    // delay line, so the tape lines up with the dry signal where a mix would comb.
    f.norm = 1.0 / std::max (1.0e-6, std::abs (passResponse (f, 1000.0, rate)));
    f.delaySamples = passDelayAt (f, 3000.0, rate);
    return f;
}

TapeStage::DeckFit TapeStage::fitDeck (Deck d, double rate)
{
    const auto& spec = deckSpec (d);
    DeckFit fit { spec.highHz, spec.lowHz };

    // The corners interact a little through the normalisation at 1 kHz: a few rounds
    for (int round = 0; round < 3; ++round)
    {
        double lo = std::log (0.5 * spec.highHz), hi = std::log (std::min (4.0 * spec.highHz, 0.45 * rate));

        for (int i = 0; i < 48; ++i)
        {
            const double mid = 0.5 * (lo + hi);
            auto trial = fit;
            trial.lossHz = std::exp (mid);
            (passResponseDb (designFilters (TapeType::typeI, trial, 0.0, rate), spec.highHz, rate) < -3.0 ? lo : hi) = mid;
        }

        fit.lossHz = std::exp (0.5 * (lo + hi));
        lo = std::log (0.2 * spec.lowHz);
        hi = std::log (2.0 * spec.lowHz);

        for (int i = 0; i < 48; ++i)
        {
            const double mid = 0.5 * (lo + hi);
            auto trial = fit;
            trial.lowCutHz = std::exp (mid);
            (passResponseDb (designFilters (TapeType::typeI, trial, 0.0, rate), spec.lowHz, rate) < -3.0 ? hi : lo) = mid;
        }

        fit.lowCutHz = std::exp (0.5 * (lo + hi));
    }

    return fit;
}

double TapeStage::responseDb (Deck d, double bias, double f)
{
    constexpr double rate = 192000.0;
    return passResponseDb (designFilters (TapeType::typeI, fitDeck (d, rate), bias, rate), f, rate);
}

double TapeStage::weightedRms (double wowDeviation, double flutterDeviation) noexcept
{
    return std::hypot (WowFlutter::wowWeightedRms() * wowDeviation, WowFlutter::flutterWeightedRms() * flutterDeviation);
}

double TapeStage::deckFlutterDeviation (Deck d) noexcept
{
    return deckSpec (d).wowFlutterWrms / WowFlutter::flutterWeightedRms();
}

double TapeStage::spacingLossDb (double spacing, double f) noexcept
{
    // exp(-2 pi d / lambda) with lambda = v / f
    return -20.0 * std::log10 (std::exp (1.0)) * twoPi * spacing * f / TapeTuning::speed;
}

double TapeStage::spacingCutoffHz (double spacing) noexcept
{
    return TapeTuning::spacingCutoff * TapeTuning::speed / (twoPi * std::max (1.0e-15, spacing));
}

double TapeStage::azimuthLossDb (double arcmin, double f) noexcept
{
    // The gap crosses the track at an angle: the replay averages the recording over w tan(theta), a
    // sinc in frequency.
    const double x = pi * TapeTuning::trackWidth * std::abs (tanArcmin (arcmin)) * f / TapeTuning::speed;
    return x < 1.0e-9 ? 0.0 : gainToDb (std::abs (std::sin (x) / x));
}

double TapeStage::azimuthDelaySeconds (double arcmin) noexcept
{
    return TapeTuning::trackPitch * tanArcmin (arcmin) / TapeTuning::speed;
}

//==============================================================================
void TapeStage::Pass::reset() noexcept
{
    hyst.reset();

    for (auto* s : { &input, &pre, &de, &hiss, &loss, &tilt, &bump, &dip, &lowCut })
        s->reset();

    for (auto& s : band)
        s.reset();
}

double TapeStage::Pass::record (const Filters& f, double x, double hScale) noexcept
{
    double h = pre.process (f.pre, input.process (f.input, x));

    for (size_t k = 0; k < band.size(); ++k)
        h = band[k].process (f.band[k], h);

    return h * hScale;
}

double TapeStage::Pass::replay (const Filters& f, double m, double comp, double hissGain) noexcept
{
    double y = de.process (f.de, m * comp);

    if (hissGain > 0.0)
        y += hissGain * hiss.process (f.hiss, noise.gaussian());

    y = loss.process (f.loss, y);
    y = tilt.process (f.tilt, y);
    y = bump.process (f.bump, y);
    y = dip.process (f.dip, y);
    y = lowCut.process (f.lowCut, y) * f.norm;

    if (! std::isfinite (y))
    {
        reset();
        y = 0.0;
    }

    return y;
}

double TapeStage::Pass::run (const Filters& f, double x, double hScale, double comp, const Hysteresis::Params& p, double hissGain) noexcept
{
    hyst.process (record (f, x, hScale), p);
    return replay (f, hyst.mean, comp, hissGain);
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

    for (int g = 0; g < maxGenerations; ++g)
    {
        const auto k = (uint64_t) g;
        ch[0].pass[(size_t) g].noise.setSeed (0x51A7A6E1ull + 0x9E3779B97F4A7C15ull * k);
        ch[1].pass[(size_t) g].noise.setSeed (0xB0B0CAFEull + 0xD1B54A32D192ED03ull * k);
        wf[(size_t) g].prepare (fs, 0x7A9E5EEDull + 0x2545F4914F6CDD1Dull * k);
    }

    dropouts.prepare (fs, 0xD0D0F00Dull);

    // The azimuth's wander: two one-pole stages of 0.5 s, updated every 32 samples. The output of the
    // second has the variance (1 + a^2) / (1 + a)^2 when the first has unit variance.
    const double updateRate = fs / 32.0;
    wanderCoeff = std::exp (-1.0 / (0.5 * updateRate));
    wanderGain = std::sqrt (1.0 - wanderCoeff * wanderCoeff);
    wanderNorm = (1.0 + wanderCoeff) / std::sqrt (1.0 + wanderCoeff * wanderCoeff);

    for (auto* s : { &sH, &sComp, &sC, &sHiss, &sWow, &sFlutter, &sAzimuth, &sWear })
        s->setTime (0.03, fs);

    for (int d = 0; d < numDecks; ++d)
        fits[(size_t) d] = fitDeck ((Deck) d, fs);

    ToneTable::get();   // build the shared table now, not on the audio thread

    needsDesign = true;
    setSettings (settings);
    reset();
}

void TapeStage::resetPasses() noexcept
{
    for (auto& c : ch)
    {
        for (auto& p : c.pass)
            p.reset();

        c.spacing = 0.0;
        c.azimuth.fill (0.0);
    }
}

void TapeStage::reset()
{
    resetPasses();

    for (auto& c : ch)
    {
        std::fill (c.delay.begin(), c.delay.end(), 0.0f);
        c.azPos = 0;
    }

    for (auto& w : wf)
        w.reset();

    dropouts.reset();
    wanderRng.setSeed (0xA21A2017ull);
    wander1 = wander2 = wanderNow = 0.0;
    wanderCounter = 0;
    writePos = 0;
    sH.reset (target.hScale);
    sComp.reset (target.comp);
    sC.reset (target.c);
    sHiss.reset (target.hiss);
    sWow.reset (target.wow);
    sFlutter.reset (target.flutter);
    sAzimuth.reset (target.azimuth);
    sWear.reset (target.wear);
    stageActive = false;
}

void TapeStage::setLowLatency (bool low) noexcept
{
    if (low == lowLatency)
        return;

    lowLatency = low;

    if (delaySize > 0)
    {
        delaySamples = low ? lowDelay : fullDelay;

        for (auto& c : ch)
            std::fill (c.delay.begin(), c.delay.end(), 0.0f);

        writePos = 0;
    }

    setSettings (settings);   // the wow limit
    sWow.reset (target.wow);
}

void TapeStage::setSettings (const TapeSettings& s) noexcept
{
    const bool structural = s.type != settings.type || s.deck != settings.deck || s.generations != settings.generations;
    const bool biasChanged = std::abs (s.bias - settings.bias) > 1.0e-9;
    settings = s;
    settings.generations = std::clamp (s.generations, 1, maxGenerations);

    if (structural || biasChanged || needsDesign)
    {
        filters = designFilters (s.type, fits[(size_t) std::clamp ((int) s.deck, 0, numDecks - 1)], s.bias, fs);

        if (structural || needsDesign)
            resetPasses();

        // Hiss calibration: white noise on the tape through the replay, band-limited to the base rate's
        // Nyquist frequency by the down-sampling.
        double power = 0.0;
        constexpr int points = 192;
        const double fTop = 0.5 * baseRate;
        const auto& f = filters;

        for (int i = 0; i < points; ++i)
        {
            const double fr = (i + 0.5) * fTop / points;
            const auto H = f.hiss.response (fr, fs) * f.loss.response (fr, fs) * f.tilt.response (fr, fs)
                         * f.bump.response (fr, fs) * f.dip.response (fr, fs) * f.lowCut.response (fr, fs) * f.norm;
            power += std::norm (H);
        }

        noisePathGain = std::sqrt (power / points * fTop / (0.5 * fs));
        passDelay = filters.delaySamples * settings.generations;
        needsDesign = false;
    }

    const auto& type = tapeTypeSpec (s.type);
    const double preAt1k = recordEqualisationDb (s.type, 1000.0);
    const auto tone = toneInfo (s.type, s.driveDb, s.bias);
    const auto tone0 = toneInfo (s.type, 0.0, s.bias);

    // Calibration: a tone at the calibrated level magnetises the tape as the reference tone does at
    // -18 dBFS, and the output comes back up by the same amount.
    const double cal = dbToGain (-s.calibrationDb);
    target.hScale = type.fieldScale * dbToGain (s.driveDb) * cal;
    target.comp = tone.comp * dbToGain (preAt1k) / cal;
    target.c = reversibility (s.bias);

    // The hiss is set for REC LEVEL 0 dB and follows the output compensation: recording hotter lowers it
    // relative to the music, as on real tape. It is given in dBFS, so it does not follow the calibration.
    const double comp0 = tone0.comp * dbToGain (preAt1k) / cal;
    target.hiss = s.hissDb <= -119.0 ? 0.0 : dbToGain (s.hissDb) / (noisePathGain * comp0);

    // The transports: the deck's own flutter and the controls'. The generations' transports run
    // independently, so their sum grows with the square root of their number; the wow is limited
    // (softly) to what the delay can hold, and the rare peaks beyond it are softened.
    target.flutter = deckFlutterDeviation (s.deck) + TapeTuning::flutterDeviation (s.flutter);
    target.wow = TapeTuning::wowDeviation (s.wow);
    target.azimuth = std::clamp (s.azimuthArcmin, -TapeTuning::maxAzimuthArcmin, TapeTuning::maxAzimuthArcmin);
    target.wear = std::clamp (s.wear, 0.0, 1.0);

    if (delaySize > 0)
    {
        const double spread = std::sqrt ((double) settings.generations);
        offsetLimit = std::max (0.0, 0.95 * (double) (delaySamples - 4) / fs - azimuthMarginSeconds() - passDelay / fs
                                        - (target.wear > 0.0 ? spacingDelayMarginSeconds() : 0.0));
        const double room = offsetLimit - spread * WowFlutter::flutterSpan() * target.flutter;
        target.wow = softLimit (target.wow, std::max (0.0, room) / (spread * WowFlutter::wowSpan()));
    }
}

double TapeStage::azimuthWander() noexcept
{
    if ((wanderCounter++ & 31) == 0)
    {
        wander1 = wanderCoeff * wander1 + wanderGain * wanderRng.gaussian();
        wander2 = wanderCoeff * wander2 + (1.0 - wanderCoeff) * wander1;
        wanderNow = wander2 * wanderNorm * TapeTuning::azimuthWanderArcmin;
    }

    return wanderNow;
}

void TapeStage::process (float* const* data, int numChannels, int numSamples, const float* wetRamp) noexcept
{
    numChannels = std::min (numChannels, 2);

    // When the stage has been fully off, skip the tape and start it fresh when it comes back.
    const bool activeNow = wetRamp == nullptr || wetRamp[0] > 0.0f || wetRamp[numSamples - 1] > 0.0f;

    if (activeNow && ! stageActive)
    {
        resetPasses();
        sH.reset (target.hScale);
        sComp.reset (target.comp);
        sC.reset (target.c);
    }

    stageActive = activeNow;

    Hysteresis::Params p;
    const auto& f = filters;
    const int gens = settings.generations;
    const double limit = std::max (0.0, (double) (delaySamples - 4));
    const double minutesToRadians = pi / (180.0 * 60.0);

    for (int i = 0; i < numSamples; ++i)
    {
        const double wet = wetRamp != nullptr ? (double) wetRamp[i] : 1.0;
        const double hs = sH.next (target.hScale);
        const double cp = sComp.next (target.comp);
        p.c = sC.next (target.c);
        const double hissGain = sHiss.next (target.hiss) * cp;

        // The transports only wobble while the stage is on, otherwise this is a plain delay.
        const double wowNow = sWow.next (target.wow) * wet, flutterNow = sFlutter.next (target.flutter) * wet;
        double offset = 0.0;

        for (int g = 0; g < gens; ++g)
            offset += wf[(size_t) g].next (wowNow, flutterNow);

        peakOffset = std::max (peakOffset, std::abs (offset));
        offset = softLimitSigned (offset, offsetLimit) * fs;

        // The replay of the last tape: azimuth (with its wander) and the head-to-tape spacing
        const double theta = sAzimuth.next (target.azimuth) + azimuthWander();
        const double tanTheta = std::tan (theta * minutesToRadians);
        const double boxLength = std::min (31.0, TapeTuning::trackWidth * std::abs (tanTheta) / TapeTuning::speed * fs);
        const double halfTrackOffset = numChannels > 1 ? 0.5 * TapeTuning::trackPitch * tanTheta / TapeTuning::speed * fs * wet : 0.0;
        const double wearNow = sWear.next (target.wear);
        std::array<double, 2> spacing {};

        if (stageActive && wearNow > 0.0)
        {
            double left = 0.0, right = 0.0;
            dropouts.next (TapeTuning::dropoutRate * wearNow, left, right);
            const double base = TapeTuning::maxWearSpacing * wearNow;
            spacing = { base + left, base + right };
        }

        // The passes, both channels generation by generation. The two channels are independent, so their
        // hysteresis is solved side by side (the same result as one at a time).
        std::array<double, 2> taped {};

        if (stageActive)
        {
            for (int c = 0; c < numChannels; ++c)
                taped[(size_t) c] = data[c][i];

            for (size_t g = 0; g < (size_t) gens; ++g)
            {
                auto& left = ch[0].pass[g];

                if (numChannels > 1)
                {
                    auto& right = ch[1].pass[g];
                    Hysteresis::processPair (left.hyst, left.record (f, taped[0], hs), right.hyst, right.record (f, taped[1], hs), p);
                    taped[0] = left.replay (f, left.hyst.mean, cp, hissGain);
                    taped[1] = right.replay (f, right.hyst.mean, cp, hissGain);
                }
                else
                {
                    taped[0] = left.run (f, taped[0], hs, cp, p, hissGain);
                }
            }
        }

        for (int c = 0; c < numChannels; ++c)
        {
            auto& st = ch[(size_t) c];
            const double x = data[c][i];
            double mixed = x;
            double d = offset;

            if (stageActive)
            {
                double y = taped[(size_t) c];

                // Spacing loss: a first-order lowpass with the cut-off of the spacing now. Without wear
                // it follows the signal, so it starts again without a step. The real loss has no phase
                // (Wallace's exp(-2 pi d / lambda) is a real factor), so the lowpass's delay at low
                // frequencies, (1 - a) / a samples, is taken back from the delay line: the dropouts
                // change the level, not the pitch.
                if (spacing[(size_t) c] > 1.0e-12)
                {
                    const double a = 1.0 - std::exp (-twoPi * spacingCutoffHz (spacing[(size_t) c]) / fs);
                    st.spacing += a * (y - st.spacing);
                    y = st.spacing;
                    d -= (1.0 - a) / a * wet;
                }
                else
                {
                    st.spacing = y;
                }

                // Azimuth loss: the average over the time the gap takes to cross the track, centred
                // (its delay of (L - 1) / 2 samples is taken back from the delay line).
                st.azimuth[(size_t) st.azPos] = y;

                if (boxLength > 1.0)
                {
                    const int whole = (int) boxLength;
                    const double part = boxLength - whole;
                    double sum = 0.0;
                    int k = st.azPos;

                    for (int j = 0; j < whole; ++j)
                    {
                        sum += st.azimuth[(size_t) k];
                        k = (k - 1) & 31;
                    }

                    y = (sum + part * st.azimuth[(size_t) k]) / boxLength;
                    d -= 0.5 * (boxLength - 1.0) * wet;
                }

                st.azPos = (st.azPos + 1) & 31;

                if (! std::isfinite (y))
                {
                    for (auto& pass : st.pass)
                        pass.reset();

                    st.spacing = 0.0;
                    st.azimuth.fill (0.0);
                    y = 0.0;
                }

                mixed = x + wet * (y - x);
                d += (c == 0 ? halfTrackOffset : -halfTrackOffset) - passDelay * wet;
            }

            // Wow & flutter: modulated delay with cubic (Hermite) interpolation
            auto* buf = st.delay.data();
            buf[writePos] = (float) mixed;
            d = std::clamp (d, -limit, limit);
            double readPos = (double) writePos - ((double) delaySamples + d);

            if (readPos < 0.0)
                readPos += delaySize;

            const int i1 = (int) readPos;
            const double t = readPos - i1;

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
}
} // namespace slitage::dsp
