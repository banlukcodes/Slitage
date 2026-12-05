#include "TubeModel.h"

namespace slitage::dsp
{
namespace
{
    /** log(1 + e^x) without overflow. */
    double softplus (double x) noexcept
    {
        if (x > 30.0)  return x;
        if (x < -30.0) return std::exp (x);
        return std::log1p (std::exp (x));
    }

    // Koren's constants for the three dual triodes, with typical gain-stage values around them.
    // Plate loads follow common designs: 100k for the high-mu 12AX7, 47k for the 12AT7, 22k for the 12AU7.
    const std::array<TriodeTable::Spec, numTriodeTypes> specs {{
        //  name     mu     ex     kg1     kp     kvb    B+      Rp        Rs       Rg      Cc       Gg      xi   Cg
        { "12AX7", 100.0, 1.40, 1060.0, 600.0, 300.0, 250.0, 100.0e3, 68.0e3, 1.0e6, 22.0e-9, 6.0e-4, 1.3, 10.0 },
        { "12AT7",  60.0, 1.35,  460.0, 300.0, 300.0, 250.0,  47.0e3, 68.0e3, 1.0e6, 22.0e-9, 6.0e-4, 1.3, 10.0 },
        { "12AU7",  21.5, 1.30, 1180.0,  84.0, 300.0, 250.0,  22.0e3, 68.0e3, 1.0e6, 22.0e-9, 6.0e-4, 1.3, 10.0 },
    }};
}

const TriodeTable::Spec& TriodeTable::spec (TubeType t) noexcept
{
    return specs[(size_t) std::clamp ((int) t, 0, numTriodeTypes - 1)];
}

const TriodeTable& TriodeTable::get (TubeType t)
{
    // Function-local statics: built once, on first use, thread-safe.
    switch (t)
    {
        case TubeType::t12AT7: { static const TriodeTable table (specs[1]); return table; }
        case TubeType::t12AU7: { static const TriodeTable table (specs[2]); return table; }
        case TubeType::t12AX7:
        case TubeType::t6L6GC:   // the power tubes have tables of their own (PentodeTable)
        case TubeType::tEL34:
        default:               { static const TriodeTable table (specs[0]); return table; }
    }
}

double TriodeTable::plateCurrent (const Spec& s, double vgk, double vpk) noexcept
{
    if (vpk <= 0.0)
        return 0.0;

    // Koren (1996): E1 = (Vp/Kp) ln(1 + exp(Kp (1/mu + Vg / sqrt(Kvb + Vp^2)))), Ip = 2 E1^Ex / Kg1
    const double e1 = vpk / s.kp * softplus (s.kp * (1.0 / s.mu + vgk / std::sqrt (s.kvb + vpk * vpk)));
    return e1 > 0.0 ? 2.0 * std::pow (e1, s.ex) / s.kg1 : 0.0;
}

double TriodeTable::gridCurrent (const Spec& s, double vgk) noexcept
{
    // Smoothed Child-Langmuir law: Ig = Gg (ln(1 + exp(Cg Vg)) / Cg)^xi
    return s.gg * std::pow (softplus (s.cg * vgk) / s.cg, s.xi);
}

TriodeTable::TriodeTable (const Spec& s) : sp (&s)
{
    // Cut-off: the plate current stops when 1/mu + Vg / sqrt(Kvb + Vp^2) < 0 with the plate at B+.
    cutoffVoltage = -std::sqrt (s.kvb + s.supply * s.supply) / s.mu;
    nominalBias = 0.4 * cutoffVoltage;

    const double supplyFromCathode = s.supply + nominalBias;   // the cathode sits at -bias above ground

    n = 4097;
    zMin = 3.0 * cutoffVoltage;     // deep in cut-off: the plate is at B+
    zMax = -2.0 * cutoffVoltage;    // far into grid current
    h = (zMax - zMin) / (double) (n - 1);
    invH = 1.0 / h;

    F.assign ((size_t) n, 0.0);
    G.assign ((size_t) n, 0.0);
    F1.assign ((size_t) n, 0.0);

    for (int i = 0; i < n; ++i)
    {
        const double z = zMin + h * i;

        // Grid: v + Rs * Ig(v) = z (monotonic in v, and v <= z because Ig >= 0)
        double lo = std::min (z, 0.0) - 1.0, hi = z;

        for (int it = 0; it < 64; ++it)
        {
            const double mid = 0.5 * (lo + hi);

            if (mid + s.gridStopper * gridCurrent (s, mid) - z > 0.0)
                hi = mid;
            else
                lo = mid;
        }

        const double vg = 0.5 * (lo + hi);
        G[(size_t) i] = vg;

        // Plate: vp + Rp * Ip(vg, vp) = B+ (monotonic in vp)
        lo = 0.0;
        hi = supplyFromCathode;

        for (int it = 0; it < 64; ++it)
        {
            const double mid = 0.5 * (lo + hi);

            if (mid + s.plateLoad * plateCurrent (s, vg, mid) - supplyFromCathode > 0.0)
                hi = mid;
            else
                lo = mid;
        }

        F[(size_t) i] = 0.5 * (lo + hi);
    }

    // Cumulative integral in table units (x = (z - zMin) / h), exact for linear interpolation
    for (int i = 1; i < n; ++i)
        F1[(size_t) i] = F1[(size_t) i - 1] + 0.5 * (F[(size_t) i - 1] + F[(size_t) i]);

    // Rest charge of the coupling capacitor: vc = Rg * Ig(s0 - vc). The right side falls as vc rises,
    // so there is exactly one solution (bisection).
    V.assign ((size_t) n, 0.0);

    auto gridCurrentAt = [this, &s] (double z) { return (z - grid (z)) / s.gridStopper; };

    for (int i = 0; i < n; ++i)
    {
        const double s0 = zMin + h * i;
        double lo = 0.0, hi = std::max (1.0e-12, s.gridLeak * gridCurrentAt (s0));

        for (int it = 0; it < 80; ++it)
        {
            const double mid = 0.5 * (lo + hi);

            if (s.gridLeak * gridCurrentAt (s0 - mid) - mid > 0.0)
                lo = mid;
            else
                hi = mid;
        }

        V[(size_t) i] = 0.5 * (lo + hi);
    }
}

double TriodeTable::equilibriumVc (double s0) const noexcept
{
    const double x = (s0 - zMin) * invH;

    if (x <= 0.0)               return V.front();
    if (x >= (double) (n - 1))  return V.back();

    const int i = (int) x;
    const double t = x - i;
    return V[(size_t) i] + t * (V[(size_t) i + 1] - V[(size_t) i]);
}

double TriodeTable::plate (double z) const noexcept
{
    const double x = (z - zMin) * invH;

    if (x <= 0.0)               return F.front();
    if (x >= (double) (n - 1))  return F.back();

    const int i = (int) x;
    const double t = x - i;
    return F[(size_t) i] + t * (F[(size_t) i + 1] - F[(size_t) i]);
}

double TriodeTable::grid (double z) const noexcept
{
    const double x = (z - zMin) * invH;

    if (x <= 0.0)
        return z;   // no grid current in cut-off

    if (x >= (double) (n - 1))
        return G.back() + 0.05 * (z - zMax);   // deep in grid current the grid barely moves

    const int i = (int) x;
    const double t = x - i;
    return G[(size_t) i] + t * (G[(size_t) i + 1] - G[(size_t) i]);
}

double TriodeTable::plateIntegral (double z) const noexcept
{
    // In table units first, then scaled by h
    const double x = (z - zMin) * invH;

    if (x <= 0.0)
        return F.front() * x * h;

    if (x >= (double) (n - 1))
        return (F1.back() + F.back() * (x - (double) (n - 1))) * h;

    const int i = (int) x;
    const double t = x - i;
    return (F1[(size_t) i] + F[(size_t) i] * t + (F[(size_t) i + 1] - F[(size_t) i]) * t * t * 0.5) * h;
}

double TriodeTable::gainAt (double z) const noexcept
{
    const double d = 4.0 * h;
    return -(plate (z + d) - plate (z - d)) / (2.0 * d);
}

//==============================================================================
namespace
{
    /** Level correction for the dynamic bias shift, simulated with the full stage for a grid of
        drive and bias settings (one table per tube type, built once). */
    class TubeLevelTable
    {
    public:
        static constexpr double driveMin = -12.0, driveStep = 3.0;
        static constexpr int numDrive = 17;   // -12 ... +36 dB
        static constexpr int numBias = 9;     // -1 ... +1

        static const TubeLevelTable& get (TubeType t)
        {
            switch (t)
            {
                case TubeType::t12AT7: { static const TubeLevelTable table (TubeType::t12AT7); return table; }
                case TubeType::t12AU7: { static const TubeLevelTable table (TubeType::t12AU7); return table; }
                case TubeType::t12AX7:
                case TubeType::t6L6GC:   // the power tubes have a table of their own (PowerLevelTable)
                case TubeType::tEL34:
                default:               { static const TubeLevelTable table (TubeType::t12AX7); return table; }
            }
        }

        double lookupDb (double driveDb, double bias) const noexcept
        {
            const double dx = std::clamp ((driveDb - driveMin) / driveStep, 0.0, (double) (numDrive - 1) - 1.0e-9);
            const double bx = std::clamp ((bias + 1.0) * 0.5 * (numBias - 1), 0.0, (double) (numBias - 1) - 1.0e-9);
            const int di = (int) dx, bi = (int) bx;
            const double dt = dx - di, bt = bx - bi;
            auto at = [this] (int d, int b) { return cells[(size_t) (d * numBias + b)]; };
            const double lo = at (di, bi) + dt * (at (di + 1, bi) - at (di, bi));
            const double hi = at (di, bi + 1) + dt * (at (di + 1, bi + 1) - at (di, bi + 1));
            return lo + bt * (hi - lo);
        }

        // Built by TubeStage, which can reach its private static helpers
        std::vector<double> cells;

    private:
        explicit TubeLevelTable (TubeType t);
    };
}

double TubeStage::tick (const TriodeTable& tab, Channel& st, double u, double s0, double A, double P0,
                        double dtOverC, double invRs, double invRg, double& residual) noexcept
{
    const double z = s0 + u - st.vc;

    if (st.first)
    {
        st.zPrev = z;
        st.first = false;
    }

    // Mean of the plate curve over [zPrev, z] (ADAA-1); residual after removing the tangent at the bias point
    const double zp = st.zPrev;
    double meanPlate;

    if (std::abs (z - zp) < 2.0e-3)
        meanPlate = tab.plate (0.5 * (z + zp));   // within a table segment or two: the midpoint is the mean
    else
        meanPlate = (tab.plateIntegral (z) - tab.plateIntegral (zp)) / (z - zp);

    residual = meanPlate - P0 + A * (0.5 * (z + zp) - s0);
    const double y = (z - s0) - residual / A;

    // Grid current charges the coupling capacitor; the grid leak discharges it.
    const double ig = (z - tab.grid (z)) * invRs;
    st.vc += ((z - s0) * invRg + ig) * dtOverC;
    st.zPrev = z;
    return y;
}

double TubeStage::restOutput (const TriodeTable& tab, double s0, double A, double P0) noexcept
{
    const double z = s0 - tab.equilibriumVc (s0);
    return (z - s0) - (tab.plate (z) - P0 + A * (z - s0)) / A;
}

TubeStage::Curve TubeStage::makeStaticCurve (const TubeSettings& s)
{
    const auto& tab = TriodeTable::get (s.type);
    const double b = std::clamp (s.bias, -1.0, 1.0);

    Curve c;
    c.type = s.type;
    c.s0 = b >= 0.0 ? tab.nominalBias * (1.0 - 0.75 * b) : tab.nominalBias * (1.0 + 0.9 * (-b));
    c.inScale = std::abs (tab.nominalBias) * gridSwingPerUnit (s.driveDb);
    c.gain = std::max (1.0e-3, tab.gainAt (c.s0));
    c.plate0 = tab.plate (c.s0);

    // Level compensation on the static curve: the alignment tone keeps its RMS level.
    constexpr int points = 96;
    const double a = alignmentPeak();
    double sum = 0.0, sumSq = 0.0;

    for (int i = 0; i < points; ++i)
    {
        const double u = a * c.inScale * std::sin (twoPi * (i + 0.5) / points);
        const double y = (c.plate0 - tab.plate (c.s0 + u)) / c.gain;
        sum += y;
        sumSq += y * y;
    }

    const double mean = sum / points;
    const double rms = std::sqrt (std::max (1.0e-30, sumSq / points - mean * mean));
    c.comp = (a * c.inScale / std::sqrt (2.0)) / rms;
    return c;
}

TubeLevelTable::TubeLevelTable (TubeType t)
{
    cells.resize ((size_t) (numDrive * numBias));
    const auto& tab = TriodeTable::get (t);
    const auto& sp = tab.getSpec();
    constexpr double rate = 48000.0;
    const int total = (int) (0.15 * rate), measured = (int) (0.02 * rate);
    const double dtOverC = 1.0 / (rate * sp.couplingCap), invRs = 1.0 / sp.gridStopper, invRg = 1.0 / sp.gridLeak;

    for (int d = 0; d < numDrive; ++d)
        for (int b = 0; b < numBias; ++b)
        {
            const auto c = TubeStage::makeCurve ({ t, driveMin + driveStep * d, -1.0 + 2.0 * b / (numBias - 1) }, false);
            TubeStage::Channel st;
            st.vc = tab.equilibriumVc (c.s0);
            const double rest = TubeStage::restOutput (tab, c.s0, c.gain, c.plate0);
            double sum = 0.0, sumSq = 0.0, residual = 0.0;

            for (int i = 0; i < total; ++i)
            {
                const double x = alignmentPeak() * std::sin (twoPi * 1000.0 * i / rate);
                const double y = (TubeStage::tick (tab, st, x * c.inScale, c.s0, c.gain, c.plate0, dtOverC, invRs, invRg, residual) - rest)
                               * c.comp / c.inScale;

                if (i >= total - measured)
                {
                    sum += y;
                    sumSq += y * y;
                }
            }

            const double mean = sum / measured;
            const double rms = std::sqrt (std::max (1.0e-30, sumSq / measured - mean * mean));
            cells[(size_t) (d * numBias + b)] = gainToDb ((alignmentPeak() / std::sqrt (2.0)) / rms);
        }
}

TubeStage::Curve TubeStage::makeCurve (const TubeSettings& s)
{
    return makeCurve (s, true);
}

TubeStage::Curve TubeStage::makeCurve (const TubeSettings& s, bool withDynamicCorrection)
{
    auto c = makeStaticCurve (s);

    if (withDynamicCorrection)
        c.comp *= levelCorrection (s.type, s.driveDb, s.bias);

    // Calibration: a tone at the calibrated level swings the grid as far as the alignment tone does at
    // -18 dBFS. The output is divided by inScale, so it comes back up by the same amount.
    c.inScale *= dbToGain (-s.calibrationDb);
    return c;
}

double TubeStage::levelCorrection (TubeType t, double driveDb, double bias)
{
    return dbToGain (TubeLevelTable::get (t).lookupDb (driveDb, bias));
}

double TubeStage::curveOutput (const Curve& c, double x) noexcept
{
    const auto& tab = TriodeTable::get (c.type);
    const double y = (c.plate0 - tab.plate (c.s0 + x * c.inScale)) / c.gain;
    return y / c.inScale * c.comp;
}

void TubeStage::prepare (double sampleRate, int)
{
    fs = sampleRate;
    dcBlock = design::firstOrderHighpass (fs, 5.0);

    for (auto* s : { &sS0, &sScale, &sGain, &sPlate0, &sComp })
        s->setTime (0.02, fs);

    // Build every table now, not on the audio thread
    for (int t = 0; t < numTriodeTypes; ++t)
        levelCorrection ((TubeType) t, 0.0, 0.0);

    peakDecay = std::exp (-1.0 / (0.3 * fs));
    table = &TriodeTable::get (currentType);
    target = makeCurve ({ currentType, 6.0, 0.0 });
    reset();
}

void TubeStage::settle() noexcept
{
    // Start at rest: capacitor charged to its equilibrium, DC blocker in its steady state
    vcEqPrev = table->equilibriumVc (sS0.value);

    for (auto& c : ch)
    {
        c = Channel {};
        c.vc = vcEqPrev;
    }
}

void TubeStage::reset()
{
    sS0.reset (target.s0);
    sScale.reset (target.inScale);
    sGain.reset (target.gain);
    sPlate0.reset (target.plate0);
    sComp.reset (target.comp);
    settle();
    distAcc = sigAcc = peakIn = 0.0;
    accCount = 0;
}

void TubeStage::setSettings (const TubeSettings& s) noexcept
{
    if (isPowerTube (s.type))
        return;   // the output tubes have their own stage (PowerStage)

    if (s.type != currentType)
    {
        // The caller fades the stage out before changing type; jump straight to the new curve.
        currentType = s.type;
        table = &TriodeTable::get (currentType);
        target = makeCurve (s);
        sS0.reset (target.s0);
        sScale.reset (target.inScale);
        sGain.reset (target.gain);
        sPlate0.reset (target.plate0);
        sComp.reset (target.comp);
        settle();
        return;
    }

    target = makeCurve (s);
}

void TubeStage::process (float* const* data, int numChannels, int numSamples, const float* wetRamp) noexcept
{
    const auto& tab = *table;
    const auto& sp = tab.getSpec();
    const double dtOverC = 1.0 / (fs * sp.couplingCap);
    const double invRs = 1.0 / sp.gridStopper, invRg = 1.0 / sp.gridLeak;
    numChannels = std::min (numChannels, 2);

    for (int i = 0; i < numSamples; ++i)
    {
        const double s0 = sS0.next (target.s0);
        const double sc = sScale.next (target.inScale);
        const double A = sGain.next (target.gain);
        const double P0 = sPlate0.next (target.plate0);
        const double comp = sComp.next (target.comp);
        const double wet = wetRamp != nullptr ? (double) wetRamp[i] : 1.0;
        const double outScale = comp / sc;

        // When the bias moves, the capacitor's rest charge moves with it and the rest output is
        // subtracted, so turning the bias changes the sound but never produces a DC step.
        const double vcEq = tab.equilibriumVc (s0);
        const double shift = vcEq - vcEqPrev;
        vcEqPrev = vcEq;
        const double rest = restOutput (tab, s0, A, P0);

        for (int c = 0; c < numChannels; ++c)
        {
            auto& st = ch[(size_t) c];
            st.vc += shift;
            const double x = data[c][i];
            const double u = x * sc;
            double residual = 0.0;
            const double y = tick (tab, st, u, s0, A, P0, dtOverC, invRs, invRg, residual);
            double out = st.dc.process (dcBlock, (y - rest) * outScale);

            if (! std::isfinite (out))
            {
                st = Channel {};
                st.vc = vcEq;
                out = 0.0;
            }

            distAcc += residual * residual / (A * A) * outScale * outScale;
            sigAcc += out * out;
            peakIn = std::max (std::abs (u), peakIn * peakDecay);

            data[c][i] = (float) (x + wet * (out - x));
        }
    }

    accCount += numSamples;

    if (accCount > (int) (fs * 0.05))
    {
        const float d = sigAcc > 1.0e-20 ? (float) std::sqrt (distAcc / sigAcc) : 0.0f;
        const float old = meter.distortion.load (std::memory_order_relaxed);
        meter.distortion.store (old + 0.3f * (d - old), std::memory_order_relaxed);
        meter.peakIn.store ((float) peakIn, std::memory_order_relaxed);
        meter.bias.store ((float) sS0.value, std::memory_order_relaxed);
        meter.vcShift.store ((float) (ch[0].vc - vcEqPrev), std::memory_order_relaxed);
        distAcc = sigAcc = 0.0;
        accCount = 0;
    }
}
} // namespace slitage::dsp
