#pragma once

#include "TubeModel.h"

#include <array>
#include <vector>

namespace slitage::dsp
{
/** A push-pull pair of output tubes in class AB1 with fixed bias, as in a power amplifier: each tube is
    driven from one side of a phase inverter, and the two plates work into the primary of an output
    transformer. Solved once and stored as tables.

    - Currents: Koren's pentode model (N. Koren, "Improved VT models for SPICE simulations", Glass Audio
      1996) with a plate-resistance term: Ia = K atan(Ep / Kvb) (1 + lambda Ep), where the cathode factor
      K = 2 E1^Ex / Kg1 and E1 = (Eg2 / Kp) ln(1 + exp(Kp (1 / mu + Eg1 / Eg2))). The screen takes a share
      of the current that grows as the plate falls towards the knee: Ig2 = K ((1 + sigma) pi/2 - atan(Ep / Kvb)).
    - The constants are fitted to the data sheets: the 6L6GC to the two class AB1 operating points of
      GE's data sheet (output power, distortion, idle and peak currents), the EL34 to the plate and
      transfer characteristics of the Ei-RC data sheet and its four push-pull operating points.
    - Output transformer: ideal, with the plate-to-plate load Raa. Va = (Raa / 4) (Ia - Ib): the plates
      sit at B - Va and B + Va, so the plate of the tube that conducts falls towards the knee.
    - Screen supply: stiff for the 6L6GC (GE's conditions); for the EL34 through the data sheet's
      common 1 kOhm resistor (not decoupled), so the screen voltage sags with the screen current.
    - Grid circuit, each side: the driver (33 kOhm) feeds a coupling capacitor (0.22 uF) and the grid
      leak to the bias supply; a grid stopper (1.5 kOhm) leads to the grid. A grid driven positive draws
      current (the triodes' law), which charges the capacitor and pushes that side towards cut-off: the
      blocking of an overdriven push-pull stage, which recovers through the grid leak.

    Everything is a function of the drive z of each side: the bias, plus the driver's open-circuit swing
    at the grid, minus the capacitor's charge. Tabulated: the grid voltage, the cathode factor K (of z,
    and of the screen voltage for the EL34) with its integral over z for anti-aliasing, the knee
    atan(Ep / Kvb) and the plate's factor atan(Ep / Kvb) (1 + lambda Ep), and the grid bias for each
    setting of the bias control. */
class PentodeTable
{
public:
    struct Spec
    {
        const char* name;
        double mu, ex, kg1, kp, kvb, lambda;   // Koren's constants and the plate-resistance term
        double screenShare;                    // sigma
        double supply;                         // B: the plates at rest (V)
        double screenSupply, screenResistor;   // screen supply (V) and its common resistor (ohm, 0 = stiff)
        double plateLoad;                      // Raa, plate to plate (ohm)
        double idleCurrent, maxDissipation;    // nominal idle current per tube (A), plate dissipation limit (W)
        double driverResistance, gridLeak, gridStopper, couplingCap;
        double gg, xi, cg;                     // grid current (the triodes' law)
    };

    static const Spec& spec (TubeType) noexcept;   // the power tube types only

    /** The shared table for a power tube type (built the first time it is asked for, thread-safe). */
    static const PentodeTable& get (TubeType);

    /** The exact model (A), for the tables, the tests and the documentation. */
    static double cathodeFactor (const Spec&, double eg1, double eg2) noexcept;
    static double plateCurrent (const Spec&, double eg1, double eg2, double ep) noexcept;
    static double screenCurrent (const Spec&, double eg1, double eg2, double ep) noexcept;
    static double gridCurrent (const Spec&, double eg1) noexcept;

    const Spec& getSpec() const noexcept   { return *sp; }

    /** Grid voltage for the drive z: lower than z when grid current flows through the source resistance. */
    double grid (double z) const noexcept;

    /** Cathode factor at drive z and screen voltage e2, and its mean over [z0, z1] (first-order
        antiderivative anti-aliasing). */
    double k (double z, double e2) const noexcept;
    double kMean (double z0, double z1, double e2) const noexcept;

    /** atan (Ep / Kvb): what sets the screen's share. */
    double knee (double ep) const noexcept;

    /** The plate current over the cathode factor, atan (Ep / Kvb) (1 + lambda Ep), its slope, and the
        segment of its table it comes from (-1 at or below 0 V, where the plate draws nothing). Linear
        within a segment. */
    double plateFactor (double ep, double& slope, int& segment) const noexcept;
    int segmentOf (double ep) const noexcept   { return ep <= 0.0 ? -1 : std::min ((int) (ep * invHA), nA - 2); }

    /** The plate swing Va for the cathode factors ka and kb, with the plates at B at rest (Newton's
        method, safeguarded by bisection, from a start value such as one extrapolated from the last
        samples). Done when a step stays within the segments of the plate factor's table it started
        from, where the equation is linear, so the step lands on the solution; or when a step is below
        tolerance times B. */
    double solvePlate (double ka, double kb, double B, double start, double tolerance = 1.0e-12) const noexcept;

    /** Screen current of both tubes at the plate swing va. */
    double screenCurrents (double ka, double kb, double B, double va) const noexcept;

    /** The static solution for the drives za and zb, with the screen voltage settled. */
    struct Point
    {
        double va, e2, ka, kb, ia, ib, i2;
    };

    Point solve (double za, double zb, double B) const noexcept;
    Point solve (double za, double zb) const noexcept   { return solve (za, zb, sp->supply); }

    /** Grid bias for the bias control: -1 = a fifth of the nominal idle current, 0 = the nominal idle
        current, +1 = the idle current at the plate's dissipation limit (geometric in between). */
    double biasFor (double bias) const noexcept;

    /** The idle current per tube at the grid bias s0. */
    double idleCurrentAt (double s0) const noexcept   { return solve (s0, s0).ia; }

    double nominalBias = -30.0;   // grid bias of the nominal operating point (V)
    double eMin = 0.0, eMax = 0.0;   // the screen voltages the tables cover
    double r4 = 0.0;                 // Raa / 4
    double sourceResistance = 0.0;   // driver || grid leak + grid stopper: what the grid current flows through
    double leakShare = 0.0;          // Rg^2 / (Rd + Rg): how grid current charges the capacitor, at the grid's scale
    double tau = 0.0;                // (Rd + Rg) Cc

private:
    explicit PentodeTable (const Spec&);

    void row (double e2, int& j, double& w) const noexcept;
    double kRow (int j, double z) const noexcept;
    double kIntegralRow (int j, double z) const noexcept;

    const Spec* sp = nullptr;
    std::vector<double> G, K, F, A, P, biasTable;
    double zMin = 0.0, zMax = 0.0, h = 1.0, invH = 1.0, gridTopSlope = 0.0;
    double invHE = 0.0, hA = 1.0, invHA = 1.0;
    int n = 0, nE = 1, nA = 0;
};

//==============================================================================
/** A linear-phase half-band low-pass for 2x up- and down-sampling: the ideal half-band (cut-off at a
    quarter of the high rate) under a Kaiser window, 4M + 3 taps. Only the centre tap (1/2) and the odd
    taps are not zero, and the odd ones are symmetric, so M + 1 values describe the filter. */
template <int M>
struct HalfBand
{
    std::array<double, M + 1> taps {};   // h[2j + 1] = h[-(2j + 1)], j = 0 ... M

    /** Up and down together delay by 2M + 1 samples at the low rate. */
    static constexpr int roundTripDelay = 2 * M + 1;

    explicit HalfBand (double beta) noexcept;

    /** The last 2M + 2 samples, in order (each sample is written twice, so they are always contiguous). */
    struct Line
    {
        static constexpr int length = 2 * M + 2;
        std::array<double, 2 * length> buffer {};
        int pos = 0;

        void push (double x) noexcept
        {
            buffer[(size_t) pos] = buffer[(size_t) (pos + length)] = x;

            if (++pos == length)
                pos = 0;
        }

        /** The sample pushed age pushes ago (0 = the newest). */
        double at (int age) const noexcept   { return buffer[(size_t) (pos + length - 1 - age)]; }

        /** The odd taps around the centre: sum of h[2j + 1] (s[t - M - 1 - j] + s[t - M + j]). */
        double odd (const HalfBand& f) const noexcept
        {
            const double* w = buffer.data() + pos;   // w[0] = s[t - 2M - 1] ... w[2M + 1] = s[t]
            double s = 0.0;

            for (int j = 0; j <= M; ++j)
                s += f.taps[(size_t) j] * (w[M - j] + w[M + 1 + j]);

            return s;
        }
    };

    /** One sample in, two out (the even phase through the odd taps, the odd phase through the centre). */
    struct Up
    {
        Line line;

        void process (const HalfBand& f, double x, double& y0, double& y1) noexcept
        {
            line.push (x);
            y0 = 2.0 * line.odd (f);
            y1 = line.at (M);
        }
    };

    /** Two samples in, one out: only the samples that are kept are filtered. */
    struct Down
    {
        Line evens, odds;

        double process (const HalfBand& f, double y0, double y1) noexcept
        {
            evens.push (y0);
            const double out = evens.odd (f) + 0.5 * odds.at (M);
            odds.push (y1);
            return out;
        }
    };
};

namespace detail
{
    /** The modified Bessel function of the first kind, order 0 (power series). */
    inline double besselI0 (double x) noexcept
    {
        const double q = 0.25 * x * x;
        double sum = 1.0, term = 1.0;

        for (int k = 1; k < 200 && term > 1.0e-17 * sum; ++k)
        {
            term *= q / ((double) k * (double) k);
            sum += term;
        }

        return sum;
    }
}

template <int M>
HalfBand<M>::HalfBand (double beta) noexcept
{
    // h[n] = sin (pi n / 2) / (pi n) times the window, |n| <= 2M + 1. The odd taps are then scaled to add up
    // to 1/2, so with the centre tap of 1/2 the gain at DC is exactly 1.
    const double half = 2.0 * M + 1.0;
    double sum = 0.0;

    for (int j = 0; j <= M; ++j)
    {
        const double n = 2.0 * j + 1.0, r = n / half;
        const double w = detail::besselI0 (beta * std::sqrt (std::max (0.0, 1.0 - r * r))) / detail::besselI0 (beta);
        taps[(size_t) j] = std::sin (0.5 * pi * n) / (pi * n) * w;
        sum += 2.0 * taps[(size_t) j];
    }

    for (auto& t : taps)
        t *= 0.5 / sum;
}

//==============================================================================
/** The push-pull output stage (the power tube types only), fed at the sections' oversampled rate.

    - Anti-aliasing: the stage runs at four times that rate (705.6 or 768 kHz) between two pairs of
      linear-phase half-band filters, with first-order antiderivative anti-aliasing on each tube's
      cathode factor (the grid clamp and cut-off). The output is delayed by delaySamples, a whole
      number of samples at every base rate.
    - The plate swing is solved each sample from both tubes' currents, so the knee and the
      cross-over between the tubes come out of the circuit.
    - The screen voltage (EL34) follows the screen current with a time constant of 10 us: at once for
      the music, and the loop stays stable.
    - Level: as for the triodes, the output is scaled so that the alignment tone keeps its level
      whatever the drive, bias and tube type. */
class PowerStage
{
public:
    void prepare (double sampleRate, int numChannels);
    void reset();

    /** Call once per block before process(). Other tube types are ignored. */
    void setSettings (const TubeSettings&) noexcept;

    /** The stage's output for the input, delayed by delaySamples (no dry signal: the caller blends). */
    void process (const float* const* in, float* const* out, int numChannels, int numSamples) noexcept;

    /** The half-band filters: 23 taps between the sections' rate and twice it, 19 between twice and
        four times it, each with more than 120 dB of stop-band rejection from 24 kHz below the half rate. */
    static constexpr int outerHalfBandM = 5, innerHalfBandM = 4;
    static constexpr double outerHalfBandBeta = 13.0, innerHalfBandBeta = 11.6;

    /** The delay at the sections' rate: the outer pair's, and the inner pair's with one more sample at
        twice the rate, which makes it a whole number. A multiple of every oversampling factor of the
        sections (1, 2, 4), so it is a whole number of samples at every base rate. */
    static constexpr int delaySamples = HalfBand<outerHalfBandM>::roundTripDelay + (HalfBand<innerHalfBandM>::roundTripDelay + 1) / 2;
    static_assert (delaySamples % 4 == 0, "the delay must be a whole number of base-rate samples");

    /** The phase inverter's two outputs differ by this much: the only source of even harmonics. */
    static constexpr double imbalance = 0.02;

    /** The time constant with which the screen voltage follows the screen current (s). */
    static constexpr double screenTime = 10.0e-6;

    /** How far the screen voltage moves each sample at this rate. */
    static double screenStepAt (double rate) noexcept   { return 1.0 - std::exp (-1.0 / (rate * screenTime)); }

    struct Curve
    {
        TubeType type = TubeType::t6L6GC;
        double s0 = -30.0, inScale = 1.0, gain = 1.0, comp = 1.0;
    };

    /** Operating point and scaling: inScale = grid volts per digital unit (as for the triodes: a peak of
        1 swings the grids by half the nominal bias at 0 dB drive), gain = the small-signal gain from the
        grid swing to Va, comp = the level compensation for the alignment tone. */
    static Curve makeCurve (const TubeSettings&, bool withDynamicCorrection = true);

    /** How much the dynamics (blocking, screen) change the level of the alignment tone, as a gain factor. */
    static double levelCorrection (TubeType, double driveDb, double bias);

    struct Channel
    {
        double ca = 0.0, cb = 0.0;   // the coupling capacitors' charge, at the grid's scale (V)
        double zaPrev = 0.0, zbPrev = 0.0, e2 = 0.0;
        double va = 0.0, vaBefore = 0.0, vaBefore2 = 0.0;   // the plate swing of the last three samples
        bool first = true;
    };

    /** One sample of the circuit for the grid swing u: returns the plate swing Va (before the output DC
        blocker). dtOverTau = the sample time over the coupling capacitors' time constant, screenStep =
        screenStepAt (the rate). Shared by process() and the calibration. */
    static double tick (const PentodeTable&, Channel&, double u, double s0, double dtOverTau, double screenStep) noexcept;

    /** A channel at rest at the bias s0. */
    static Channel restingChannel (const PentodeTable&, double s0) noexcept;

private:
    /** One audio channel: the circuit, the half-band filters around it and the output's DC blocker. */
    struct Lane
    {
        Channel tube;
        HalfBand<outerHalfBandM>::Up up1;
        HalfBand<innerHalfBandM>::Up up2;
        HalfBand<innerHalfBandM>::Down down2;
        HalfBand<outerHalfBandM>::Down down1;
        double held = 0.0;   // the extra sample of delay at twice the rate
        BiquadState dc;
    };

    /** One sample at the sections' rate through the oversampled circuit: Va, delaySamples later. */
    double render (const PentodeTable&, Lane&, double u, double s0, double dtOverTau) const noexcept;

    void settle() noexcept;

    double fs = 192000.0, innerStep = 0.0;
    TubeType currentType = TubeType::t6L6GC;
    const PentodeTable* table = nullptr;
    HalfBand<outerHalfBandM> outer { outerHalfBandBeta };
    HalfBand<innerHalfBandM> inner { innerHalfBandBeta };
    std::array<Lane, 2> lanes {};
    BiquadCoeffs dcBlock;

    Curve target {};
    TubeSettings last {};
    Smoother sS0, sScale, sGain, sComp;
};
} // namespace slitage::dsp
