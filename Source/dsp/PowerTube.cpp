#include "PowerTube.h"

namespace slitage::dsp
{
namespace
{
    constexpr double halfPi = 0.5 * pi;

    /** log(1 + e^x) without overflow. */
    double softplus (double x) noexcept
    {
        if (x > 30.0)  return x;
        if (x < -30.0) return std::exp (x);
        return std::log1p (std::exp (x));
    }

    // Koren's pentode constants fitted to the data sheets (see the class comment), with the circuits of
    // the data sheets' operating points: the 6L6GC at 450 V with a stiff 400 V screen supply into 5.6k
    // plate to plate (GE: 55 W, 1.8 %), the EL34 at 420 V with a 425 V screen supply through a common
    // 1k resistor into 3.4k (Ei-RC: 55 W, 5 %). Grid leaks: 100k for the 6L6GC (GE's fixed-bias maximum),
    // 220k for the EL34.
    const std::array<PentodeTable::Spec, numTubeTypes - numTriodeTypes> specs {{
        //  name     mu     ex       kg1      kp      kvb     lambda      sigma    B      Vs     Rg2     Raa     idle   Pmax  Rd      Rg       Rs      Cc       Gg      xi   Cg
        { "6L6GC",  8.7, 1.377,  1854.0,  35.26,  10.53,  0.0,        0.03,   450.0, 400.0,    0.0, 5600.0, 0.058, 30.0, 33.0e3, 100.0e3, 1.5e3, 0.22e-6, 6.0e-4, 1.3, 10.0 },
        { "EL34",  13.0, 1.4686,  991.73, 45.165, 12.347, 7.4747e-4, 0.1728, 420.0, 425.0, 1000.0, 3400.0, 0.030, 25.0, 33.0e3, 220.0e3, 1.5e3, 0.22e-6, 6.0e-4, 1.3, 10.0 },
    }};

    double lerp (double a, double b, double t) noexcept   { return a + t * (b - a); }
}

const PentodeTable::Spec& PentodeTable::spec (TubeType t) noexcept
{
    return specs[(size_t) std::clamp ((int) t - numTriodeTypes, 0, numTubeTypes - numTriodeTypes - 1)];
}

const PentodeTable& PentodeTable::get (TubeType t)
{
    // Function-local statics: built once, on first use, thread-safe.
    switch (t)
    {
        case TubeType::tEL34:  { static const PentodeTable table (specs[1]); return table; }
        case TubeType::t6L6GC:
        case TubeType::t12AX7:
        case TubeType::t12AT7:
        case TubeType::t12AU7:
        default:               { static const PentodeTable table (specs[0]); return table; }
    }
}

double PentodeTable::cathodeFactor (const Spec& s, double eg1, double eg2) noexcept
{
    eg2 = std::max (eg2, 1.0);
    const double e1 = eg2 / s.kp * softplus (s.kp * (1.0 / s.mu + eg1 / eg2));
    return e1 > 0.0 ? 2.0 * std::pow (e1, s.ex) / s.kg1 : 0.0;
}

double PentodeTable::plateCurrent (const Spec& s, double eg1, double eg2, double ep) noexcept
{
    if (ep <= 0.0)
        return 0.0;

    return cathodeFactor (s, eg1, eg2) * std::atan (ep / s.kvb) * (1.0 + s.lambda * ep);
}

double PentodeTable::screenCurrent (const Spec& s, double eg1, double eg2, double ep) noexcept
{
    return cathodeFactor (s, eg1, eg2) * (halfPi * (1.0 + s.screenShare) - std::atan (std::max (ep, 0.0) / s.kvb));
}

double PentodeTable::gridCurrent (const Spec& s, double eg1) noexcept
{
    return s.gg * std::pow (softplus (s.cg * eg1) / s.cg, s.xi);
}

PentodeTable::PentodeTable (const Spec& s) : sp (&s)
{
    r4 = 0.25 * s.plateLoad;
    sourceResistance = s.driverResistance * s.gridLeak / (s.driverResistance + s.gridLeak) + s.gridStopper;
    leakShare = s.gridLeak * s.gridLeak / (s.driverResistance + s.gridLeak);
    tau = (s.driverResistance + s.gridLeak) * s.couplingCap;

    // Drive: from deep cut-off (no current even at the full screen voltage) to far into grid current.
    // Above the table the grid current holds the grid, and the driver can swing no further.
    n = 4097;
    zMin = -(s.screenSupply / s.mu + 8.0 * s.screenSupply / s.kp);
    zMax = 120.0;
    h = (zMax - zMin) / (double) (n - 1);
    invH = 1.0 / h;

    // Grid: v + Rsource * Ig(v) = z (monotonic in v, and v <= z because Ig >= 0)
    G.assign ((size_t) n, 0.0);

    for (int i = 0; i < n; ++i)
    {
        const double z = zMin + h * i;
        double lo = std::min (z, 0.0) - 1.0, hi = z;

        for (int it = 0; it < 64; ++it)
        {
            const double mid = 0.5 * (lo + hi);

            if (mid + sourceResistance * gridCurrent (s, mid) - z > 0.0)
                hi = mid;
            else
                lo = mid;
        }

        G[(size_t) i] = 0.5 * (lo + hi);
    }

    gridTopSlope = (G[(size_t) n - 1] - G[(size_t) n - 2]) * invH;

    // Screen voltages: the supply alone when it is stiff; through a resistor down to a quarter of it
    eMax = s.screenSupply;

    if (s.screenResistor > 0.0)
    {
        nE = 33;
        eMin = 0.25 * eMax;
        invHE = (double) (nE - 1) / (eMax - eMin);
    }
    else
    {
        nE = 1;
        eMin = eMax;
        invHE = 0.0;
    }

    // Cathode factor and its running integral over z (in table units, exact for linear interpolation)
    K.assign ((size_t) (nE * n), 0.0);
    F.assign ((size_t) (nE * n), 0.0);

    for (int j = 0; j < nE; ++j)
    {
        const double e2 = nE > 1 ? eMin + (eMax - eMin) * j / (double) (nE - 1) : eMax;
        double* r = K.data() + (size_t) j * (size_t) n;
        double* f = F.data() + (size_t) j * (size_t) n;

        for (int i = 0; i < n; ++i)
            r[i] = cathodeFactor (s, G[(size_t) i], e2);

        for (int i = 1; i < n; ++i)
            f[i] = f[i - 1] + 0.5 * (r[i - 1] + r[i]);
    }

    // The knee and the plate factor, over every plate voltage the swing can reach (0 ... 2 B)
    nA = 4097;
    hA = 2.1 * s.supply / (double) (nA - 1);
    invHA = 1.0 / hA;
    A.assign ((size_t) nA, 0.0);
    P.assign ((size_t) nA, 0.0);

    for (int i = 0; i < nA; ++i)
    {
        const double ep = hA * i;
        A[(size_t) i] = std::atan (ep / s.kvb);
        P[(size_t) i] = A[(size_t) i] * (1.0 + s.lambda * ep);
    }

    // The bias control: the idle current, geometric between a fifth of the nominal and the dissipation limit
    constexpr int points = 65;
    biasTable.assign ((size_t) points, 0.0);
    const double hot = s.maxDissipation / s.supply;

    for (int i = 0; i < points; ++i)
    {
        const double b = -1.0 + 2.0 * i / (double) (points - 1);
        const double wanted = b >= 0.0 ? s.idleCurrent * std::pow (hot / s.idleCurrent, b)
                                       : s.idleCurrent * std::pow (0.2, -b);
        double lo = zMin, hi = 0.0;

        for (int it = 0; it < 60; ++it)
        {
            const double mid = 0.5 * (lo + hi);

            if (idleCurrentAt (mid) > wanted)
                hi = mid;
            else
                lo = mid;
        }

        biasTable[(size_t) i] = 0.5 * (lo + hi);
    }

    nominalBias = biasTable[(size_t) points / 2];
}

double PentodeTable::biasFor (double bias) const noexcept
{
    const double x = (std::clamp (bias, -1.0, 1.0) + 1.0) * 0.5 * (double) (biasTable.size() - 1);
    const int i = std::min ((int) x, (int) biasTable.size() - 2);
    return lerp (biasTable[(size_t) i], biasTable[(size_t) i + 1], x - i);
}

double PentodeTable::grid (double z) const noexcept
{
    const double x = (z - zMin) * invH;

    if (x <= 0.0)
        return z;   // no grid current in cut-off

    if (x >= (double) (n - 1))
        return G.back() + gridTopSlope * (z - zMax);

    const int i = (int) x;
    return lerp (G[(size_t) i], G[(size_t) i + 1], x - i);
}

void PentodeTable::row (double e2, int& j, double& w) const noexcept
{
    if (nE == 1)
    {
        j = 0;
        w = 0.0;
        return;
    }

    const double y = std::clamp ((e2 - eMin) * invHE, 0.0, (double) (nE - 1));
    j = std::min ((int) y, nE - 2);
    w = y - j;
}

double PentodeTable::kRow (int j, double z) const noexcept
{
    const double* r = K.data() + (size_t) j * (size_t) n;
    const double x = (z - zMin) * invH;

    if (x <= 0.0)               return r[0];
    if (x >= (double) (n - 1))  return r[n - 1];

    const int i = (int) x;
    return lerp (r[i], r[i + 1], x - i);
}

double PentodeTable::kIntegralRow (int j, double z) const noexcept
{
    const double* r = K.data() + (size_t) j * (size_t) n;
    const double* f = F.data() + (size_t) j * (size_t) n;
    const double x = (z - zMin) * invH;

    if (x <= 0.0)
        return r[0] * x * h;

    if (x >= (double) (n - 1))
        return (f[n - 1] + r[n - 1] * (x - (double) (n - 1))) * h;

    const int i = (int) x;
    const double t = x - i;
    return (f[i] + r[i] * t + (r[i + 1] - r[i]) * t * t * 0.5) * h;
}

double PentodeTable::k (double z, double e2) const noexcept
{
    int j;
    double w;
    row (e2, j, w);
    const double a = kRow (j, z);
    return w > 0.0 ? lerp (a, kRow (j + 1, z), w) : a;
}

double PentodeTable::kMean (double z0, double z1, double e2) const noexcept
{
    int j;
    double w;
    row (e2, j, w);
    const double d = z1 - z0;

    if (std::abs (d) < 0.5 * h)
    {
        // Within a table segment: the midpoint is the mean
        const double zm = 0.5 * (z0 + z1);
        const double a = kRow (j, zm);
        return w > 0.0 ? lerp (a, kRow (j + 1, zm), w) : a;
    }

    const double a = kIntegralRow (j, z1) - kIntegralRow (j, z0);
    const double b = w > 0.0 ? kIntegralRow (j + 1, z1) - kIntegralRow (j + 1, z0) : a;
    return lerp (a, b, w) / d;
}

double PentodeTable::knee (double ep) const noexcept
{
    // Beyond the table: the last segment, continued
    const int i = segmentOf (ep);

    if (i < 0)
        return 0.0;

    return lerp (A[(size_t) i], A[(size_t) i + 1], ep * invHA - i);
}

double PentodeTable::plateFactor (double ep, double& slope, int& segment) const noexcept
{
    segment = segmentOf (ep);

    if (segment < 0)
    {
        slope = 0.0;
        return 0.0;
    }

    const double p0 = P[(size_t) segment], p1 = P[(size_t) segment + 1];
    slope = (p1 - p0) * invHA;
    return p0 + slope * (ep - hA * segment);
}

double PentodeTable::solvePlate (double ka, double kb, double B, double v, double tolerance) const noexcept
{
    // f(v) = v - (Raa/4) (ka P(B - v) - kb P(B + v)) rises with v, from below 0 at -B to above 0 at +B
    double lo = -B, hi = B;
    v = std::clamp (v, lo, hi);

    for (int it = 0; it < 40; ++it)
    {
        double sa, sb;
        int ia, ib;
        const double pa = plateFactor (B - v, sa, ia), pb = plateFactor (B + v, sb, ib);
        const double f = v - r4 * (ka * pa - kb * pb);

        if (f > 0.0)
            hi = v;
        else
            lo = v;

        const double slope = 1.0 + r4 * (ka * sa + kb * sb);
        double next = v - f / slope;

        // Converged: within both segments f is linear, so the step landed on the solution; or the step
        // is below the tolerance (also when it rounds to v itself, which may sit on the bracket's edge)
        if ((segmentOf (B - next) == ia && segmentOf (B + next) == ib) || std::abs (next - v) <= tolerance * B)
            return next;

        if (! (next > lo && next < hi))
            next = 0.5 * (lo + hi);

        v = next;
    }

    return v;
}

double PentodeTable::screenCurrents (double ka, double kb, double B, double va) const noexcept
{
    const double top = halfPi * (1.0 + sp->screenShare);
    return ka * (top - knee (B - va)) + kb * (top - knee (B + va));
}

PentodeTable::Point PentodeTable::solve (double za, double zb, double B) const noexcept
{
    const auto& s = *sp;

    auto at = [&] (double e2, double start)
    {
        Point p {};
        double slope;
        int segment;
        p.e2 = e2;
        p.ka = k (za, e2);
        p.kb = k (zb, e2);
        p.va = solvePlate (p.ka, p.kb, B, start);
        p.i2 = screenCurrents (p.ka, p.kb, B, p.va);
        p.ia = p.ka * plateFactor (B - p.va, slope, segment);
        p.ib = p.kb * plateFactor (B + p.va, slope, segment);
        return p;
    };

    if (s.screenResistor <= 0.0)
        return at (eMax, 0.0);

    // The screen voltage e2 where e2 = Vs - Rg2 i2(e2). The difference rises with e2: the Illinois
    // method (regula falsi) between the bottom of the tables and the supply.
    auto residual = [&s] (const Point& p) { return p.e2 - (s.screenSupply - s.screenResistor * p.i2); };
    auto a = at (eMin, 0.0), b = at (eMax, a.va);
    double ra = residual (a), rb = residual (b);

    if (ra >= 0.0) return a;   // the screen would sag below the tables: held at their bottom
    if (rb <= 0.0) return b;   // no screen current

    for (int it = 0; it < 60; ++it)
    {
        const auto c = at ((a.e2 * rb - b.e2 * ra) / (rb - ra), b.va);
        const double rc = residual (c);

        if (std::abs (rc) < 1.0e-9 * eMax || std::abs (b.e2 - a.e2) < 1.0e-12 * eMax)
            return c;

        if ((rc > 0.0) == (rb > 0.0))
        {
            ra *= 0.5;   // the same end moved twice: halve the other one's weight
        }
        else
        {
            a = b;
            ra = rb;
        }

        b = c;
        rb = rc;
    }

    return b;
}

//==============================================================================
namespace
{
    /** Level correction for the dynamics (blocking, screen), simulated with the full stage for a grid of
        drive and bias settings (one table per power tube type, built once). */
    class PowerLevelTable
    {
    public:
        static constexpr double driveMin = -12.0, driveStep = 3.0;
        static constexpr int numDrive = 17;   // -12 ... +36 dB
        static constexpr int numBias = 9;     // -1 ... +1

        static const PowerLevelTable& get (TubeType t)
        {
            if (t == TubeType::tEL34)
            {
                static const PowerLevelTable table (TubeType::tEL34);
                return table;
            }

            static const PowerLevelTable table (TubeType::t6L6GC);
            return table;
        }

        double lookupDb (double driveDb, double bias) const noexcept
        {
            const double dx = std::clamp ((driveDb - driveMin) / driveStep, 0.0, (double) (numDrive - 1) - 1.0e-9);
            const double bx = std::clamp ((bias + 1.0) * 0.5 * (numBias - 1), 0.0, (double) (numBias - 1) - 1.0e-9);
            const int di = (int) dx, bi = (int) bx;
            auto at = [this] (int d, int b) { return cells[(size_t) (d * numBias + b)]; };
            const double lo = lerp (at (di, bi), at (di + 1, bi), dx - di);
            const double hi = lerp (at (di, bi + 1), at (di + 1, bi + 1), dx - di);
            return lerp (lo, hi, bx - bi);
        }

    private:
        explicit PowerLevelTable (TubeType t)
        {
            cells.resize ((size_t) (numDrive * numBias));
            const auto& tab = PentodeTable::get (t);

            // At the sections' rate (the circuit itself runs at four times it): the blocking and the
            // screen are slow next to a sample, and the level of the waveform does not depend on how
            // finely it is sampled.
            constexpr double rate = 192000.0;
            constexpr int period = 192;   // 1 kHz: every period repeats exactly once the stage has settled
            const int maxPeriods = (int) std::ceil ((5.5 * tab.tau + 0.02) * 1000.0);
            const double dtOverTau = 1.0 / (rate * tab.tau), screenStep = PowerStage::screenStepAt (rate);
            const double a = alignmentPeak();

            for (int d = 0; d < numDrive; ++d)
                for (int b = 0; b < numBias; ++b)
                {
                    const auto c = PowerStage::makeCurve ({ t, driveMin + driveStep * d, -1.0 + 2.0 * b / (numBias - 1) }, false);
                    auto st = PowerStage::restingChannel (tab, c.s0);

                    // The capacitors start where the sine keeps them without grid current (the steady
                    // state of the update in tick() for u sin(w n): -u k sin w / |e^jw - 1 + k|^2 at n = 0)
                    const double k = dtOverTau, w = twoPi / period, u = a * c.inScale;
                    const double steady = -k * std::sin (w) / (std::pow (std::cos (w) - 1.0 + k, 2.0) + std::pow (std::sin (w), 2.0));
                    st.ca = u * (1.0 + PowerStage::imbalance) * steady;
                    st.cb = -u * (1.0 - PowerStage::imbalance) * steady;

                    double rms = 0.0, previous = -1.0;

                    for (int p = 0; p < maxPeriods; ++p)
                    {
                        double sum = 0.0, sumSq = 0.0;

                        for (int i = 0; i < period; ++i)
                        {
                            const double x = a * std::sin (twoPi * i / period);
                            const double y = PowerStage::tick (tab, st, x * c.inScale, c.s0, dtOverTau, screenStep) * c.comp / (c.inScale * c.gain);
                            sum += y;
                            sumSq += y * y;
                        }

                        const double mean = sum / period;
                        rms = std::sqrt (std::max (1.0e-30, sumSq / period - mean * mean));

                        if (p >= 3 && std::abs (rms - previous) < 1.0e-6 * rms)
                            break;

                        previous = rms;
                    }

                    cells[(size_t) (d * numBias + b)] = gainToDb ((a / std::sqrt (2.0)) / rms);
                }
        }

        std::vector<double> cells;
    };
}

PowerStage::Channel PowerStage::restingChannel (const PentodeTable& tab, double s0) noexcept
{
    Channel c;
    c.e2 = tab.solve (s0, s0).e2;
    return c;
}

double PowerStage::tick (const PentodeTable& tab, Channel& st, double u, double s0, double dtOverTau, double screenStep) noexcept
{
    const auto& sp = tab.getSpec();
    const double ua = u * (1.0 + imbalance), ub = -u * (1.0 - imbalance);
    const double za = s0 + ua - st.ca, zb = s0 + ub - st.cb;

    if (st.first)
    {
        st.zaPrev = za;
        st.zbPrev = zb;
        st.first = false;
    }

    // Each tube's cathode factor, averaged over the step (ADAA-1). The average of a current that is
    // never negative: the tube cuts off cleanly. The half-sample delay this adds is 0.65 us.
    const double e2 = st.e2;
    const double ka = tab.kMean (st.zaPrev, za, e2);
    const double kb = tab.kMean (st.zbPrev, zb, e2);

    // Started from the parabola through the last three samples: at four times the sections' rate one
    // or two Newton steps, and the result agrees with a full solution to well below the float output's
    // resolution.
    const double B = sp.supply;
    const double va = tab.solvePlate (ka, kb, B, 3.0 * (st.va - st.vaBefore) + st.vaBefore2, 1.0e-7);

    // The screen voltage follows the screen current through the common resistor
    if (sp.screenResistor > 0.0)
    {
        const double settled = sp.screenSupply - sp.screenResistor * tab.screenCurrents (ka, kb, B, va);
        st.e2 = std::clamp (e2 + screenStep * (settled - e2), tab.eMin, tab.eMax);
    }

    // Grid current charges the coupling capacitors; the grid leak discharges them
    const double iga = (za - tab.grid (za)) / tab.sourceResistance;
    const double igb = (zb - tab.grid (zb)) / tab.sourceResistance;
    st.ca += ((ua - st.ca) + tab.leakShare * iga) * dtOverTau;
    st.cb += ((ub - st.cb) + tab.leakShare * igb) * dtOverTau;

    st.zaPrev = za;
    st.zbPrev = zb;
    st.vaBefore2 = st.vaBefore;
    st.vaBefore = st.va;
    st.va = va;
    return va;
}

PowerStage::Curve PowerStage::makeCurve (const TubeSettings& s, bool withDynamicCorrection)
{
    const auto& tab = PentodeTable::get (s.type);

    Curve c;
    c.type = s.type;
    c.s0 = tab.biasFor (s.bias);
    c.inScale = std::abs (tab.nominalBias) * TubeStage::gridSwingPerUnit (s.driveDb);

    auto swing = [&tab, &c] (double u) { return tab.solve (c.s0 + u * (1.0 + imbalance), c.s0 - u * (1.0 - imbalance)).va; };

    // Small-signal gain from the grid swing to Va at the bias point
    const double d = 1.0e-3 * std::abs (tab.nominalBias);
    c.gain = std::max (1.0e-6, (swing (d) - swing (-d)) / (2.0 * d));

    // Level compensation on the static curve: the alignment tone keeps its RMS level
    constexpr int points = 96;
    const double a = alignmentPeak();
    double sum = 0.0, sumSq = 0.0;

    for (int i = 0; i < points; ++i)
    {
        const double y = swing (a * c.inScale * std::sin (twoPi * (i + 0.5) / points)) / c.gain;
        sum += y;
        sumSq += y * y;
    }

    const double mean = sum / points;
    const double rms = std::sqrt (std::max (1.0e-30, sumSq / points - mean * mean));
    c.comp = (a * c.inScale / std::sqrt (2.0)) / rms;

    if (withDynamicCorrection)
        c.comp *= levelCorrection (s.type, s.driveDb, s.bias);

    // Calibration: a tone at the calibrated level swings the grids as far as the alignment tone does
    // at -18 dBFS; the output is divided by inScale, so it comes back up by the same amount.
    c.inScale *= dbToGain (-s.calibrationDb);
    return c;
}

double PowerStage::levelCorrection (TubeType t, double driveDb, double bias)
{
    return dbToGain (PowerLevelTable::get (t).lookupDb (driveDb, bias));
}

void PowerStage::prepare (double sampleRate, int)
{
    fs = sampleRate;
    innerStep = screenStepAt (4.0 * fs);
    dcBlock = design::firstOrderHighpass (fs, 5.0);

    for (auto* s : { &sS0, &sScale, &sGain, &sComp })
        s->setTime (0.02, fs);

    // Build every table now, not on the audio thread
    for (int t = numTriodeTypes; t < numTubeTypes; ++t)
        levelCorrection ((TubeType) t, 0.0, 0.0);

    table = &PentodeTable::get (currentType);
    last = { currentType, 6.0, 0.0 };
    target = makeCurve (last);
    reset();
}

void PowerStage::settle() noexcept
{
    // At rest both tubes draw the same current: Va is 0, and so is everything in the filters
    const auto rest = restingChannel (*table, sS0.value);

    for (auto& lane : lanes)
    {
        lane = Lane {};
        lane.tube = rest;
    }
}

void PowerStage::reset()
{
    sS0.reset (target.s0);
    sScale.reset (target.inScale);
    sGain.reset (target.gain);
    sComp.reset (target.comp);
    settle();
}

void PowerStage::setSettings (const TubeSettings& s) noexcept
{
    if (! isPowerTube (s.type))
        return;

    if (table != nullptr && s.type == last.type && exactly (s.driveDb, last.driveDb) && exactly (s.bias, last.bias)
        && exactly (s.calibrationDb, last.calibrationDb))
        return;

    last = s;
    target = makeCurve (s);

    if (s.type != currentType || table == nullptr)
    {
        // The caller fades the stage out before changing type; jump straight to the new curve.
        currentType = s.type;
        table = &PentodeTable::get (currentType);
        sS0.reset (target.s0);
        sScale.reset (target.inScale);
        sGain.reset (target.gain);
        sComp.reset (target.comp);
        settle();
    }
}

double PowerStage::render (const PentodeTable& tab, Lane& lane, double u, double s0, double dtOverTau) const noexcept
{
    // Up to twice the rate, and to four times it with one sample more at twice the rate (which makes
    // the inner pair's delay a whole number of samples at the sections' rate); the circuit; and down.
    double a[2], r[2];
    lane.up1.process (outer, u, a[0], a[1]);

    for (int k = 0; k < 2; ++k)
    {
        const double x = lane.held;
        lane.held = a[k];

        double b0, b1;
        lane.up2.process (inner, x, b0, b1);
        const double v0 = tick (tab, lane.tube, b0, s0, dtOverTau, innerStep);
        const double v1 = tick (tab, lane.tube, b1, s0, dtOverTau, innerStep);
        r[k] = lane.down2.process (inner, v0, v1);
    }

    return lane.down1.process (outer, r[0], r[1]);
}

void PowerStage::process (const float* const* in, float* const* out, int numChannels, int numSamples) noexcept
{
    const auto& tab = *table;
    const double dtOverTau = 1.0 / (4.0 * fs * tab.tau);
    numChannels = std::min (numChannels, 2);

    for (int i = 0; i < numSamples; ++i)
    {
        const double s0 = sS0.next (target.s0);
        const double sc = sScale.next (target.inScale);
        const double A = sGain.next (target.gain);
        const double comp = sComp.next (target.comp);
        const double outScale = comp / (sc * A);

        for (int c = 0; c < numChannels; ++c)
        {
            auto& lane = lanes[(size_t) c];
            double y = lane.dc.process (dcBlock, render (tab, lane, (double) in[c][i] * sc, s0, dtOverTau) * outScale);

            if (! std::isfinite (y))
            {
                lane = Lane {};
                lane.tube = restingChannel (tab, s0);
                y = 0.0;
            }

            out[c][i] = (float) y;
        }
    }
}
} // namespace slitage::dsp
