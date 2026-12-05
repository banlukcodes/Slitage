#pragma once

#include "Common.h"
#include "Filters.h"

#include <array>
#include <atomic>
#include <vector>

namespace slitage::dsp
{
/** The preamp triodes first, then the push-pull output tubes (see PowerTube.h). */
enum class TubeType { t12AX7 = 0, t12AT7, t12AU7, t6L6GC, tEL34 };
constexpr int numTubeTypes = 5;
constexpr int numTriodeTypes = 3;

constexpr bool isPowerTube (TubeType t) noexcept   { return (int) t >= numTriodeTypes; }

/** One common-cathode triode gain stage, solved once and stored as tables.

    The circuit: the signal reaches the grid through a coupling capacitor and a grid stopper,
    a grid leak resistor goes to ground, the cathode is fully bypassed and the plate is fed
    from B+ through the plate resistor.

    - Plate current: Koren's triode model (N. Koren, "Improved VT models for SPICE simulations",
      Glass Audio 1996), with his published constants for each tube.
    - Grid current when the grid goes positive: a smoothed 3/2-power law in the form of
      K. Dempwolf and U. Zölzer, "A physically-motivated triode model for circuit simulations", DAFx 2011.

    Everything is a function of one variable, z = the voltage driving the grid stopper, measured
    from the cathode (signal + bias - coupling-capacitor charge). For each z the grid voltage is
    solved from the grid stopper and the grid current, and the plate voltage from the load line. */
class TriodeTable
{
public:
    struct Spec
    {
        const char* name;
        double mu, ex, kg1, kp, kvb;    // Koren's constants
        double supply, plateLoad;       // B+ (V) and plate resistor (ohm)
        double gridStopper, gridLeak, couplingCap;
        double gg, xi, cg;              // grid current constants
    };

    static const Spec& spec (TubeType) noexcept;

    /** The shared table for a tube type (built the first time it is asked for, thread-safe). */
    static const TriodeTable& get (TubeType);

    /** Plate voltage relative to the cathode. Decreasing in z. */
    double plate (double z) const noexcept;

    /** Antiderivative of plate(), exact for the piecewise-linear table (used for anti-aliasing). */
    double plateIntegral (double z) const noexcept;

    /** Grid voltage relative to the cathode (lower than z when grid current flows). */
    double grid (double z) const noexcept;

    /** Small-signal slope -d plate / dz around z (the stage's voltage gain). */
    double gainAt (double z) const noexcept;

    /** Charge of the coupling capacitor at rest for the grid bias s0: the grid leak carries exactly
        the grid current that flows at that bias (non-zero when the tube is biased hot). */
    double equilibriumVc (double s0) const noexcept;

    const Spec& getSpec() const noexcept   { return *sp; }
    double nominalBias = -1.0;    // grid bias of the nominal operating point (V)
    double cutoffVoltage = -2.5;  // grid voltage where the plate current stops (V)

    /** Plate current (A) of the Koren model, for tests and documentation. */
    static double plateCurrent (const Spec&, double vgk, double vpk) noexcept;
    static double gridCurrent (const Spec&, double vgk) noexcept;

private:
    explicit TriodeTable (const Spec&);

    const Spec* sp = nullptr;
    std::vector<double> F, F1, G, V;
    double zMin = 0.0, zMax = 0.0, h = 1.0, invH = 1.0;
    int n = 0;
};

//==============================================================================
/** Settings of the tube stage. drive and bias are mapped to grid volts inside. */
struct TubeSettings
{
    TubeType type = TubeType::t12AX7;
    double driveDb = 6.0;   // gain into the grid relative to the nominal level
    double bias = 0.0;      // -1 = cold (towards cut-off) ... 0 = nominal ... +1 = hot (towards grid current)

    /** Calibration: where 0 VU sits, relative to -18 dBFS (+4 = 0 VU at -14 dBFS). The stage is driven
        that much less and its output raised by the same amount, so a tone at the calibrated level
        behaves exactly as a tone at -18 dBFS does at the standard calibration. */
    double calibrationDb = 0.0;
};

/** The triode stage at the oversampled rate (the preamp tube types only).

    - Anti-aliasing: first-order antiderivative anti-aliasing (Parker, Zavalishin & Le Bivic, DAFx 2016;
      Bilbao, Esqueda, Parker & Välimäki, IEEE SPL 2017) applied to the nonlinear part only, so the
      linear part keeps exact timing, on top of the oversampling.
    - Blocking: grid current charges the coupling capacitor, which shifts the bias after loud peaks
      and recovers through the grid leak (the "bloom" of a driven tube stage).
    - Level: the output is scaled so that the alignment tone (1 kHz at -18 dBFS RMS) keeps its level
      whatever the drive, bias and tube type, so changes can be compared at equal loudness. */
class TubeStage
{
public:
    void prepare (double sampleRate, int numChannels);
    void reset();

    /** Call once per block before process(). */
    void setSettings (const TubeSettings&) noexcept;

    /** In-place processing. wet: 0 = bypass, 1 = tube, ramped by the caller. */
    void process (float* const* data, int numChannels, int numSamples, const float* wetRamp) noexcept;

    /** Analysis for the display (read on the GUI thread). */
    struct Meter
    {
        std::atomic<float> distortion { 0.0f };  // RMS of the nonlinear part / RMS of the output
        std::atomic<float> peakIn { 0.0f };      // peak grid swing (V), slowly decaying
        std::atomic<float> bias { -1.0f };       // current operating point (V)
        std::atomic<float> vcShift { 0.0f };     // bias shift from grid current (V)
    };

    Meter meter;

    /** Operating point and scaling of the current settings. comp keeps the alignment tone at its
        level, measured on the whole stage including the coupling capacitor (simulated once per
        tube type, see levelCorrection()). */
    struct Curve
    {
        TubeType type;
        double s0, inScale, gain, plate0, comp;
    };

    static Curve makeCurve (const TubeSettings&);

    /** Peak grid swing, in units of the nominal grid bias, for a digital peak of 1 at this drive. At 0 dB
        drive, full scale swings the grid by half the bias; the alignment tone's peaks reach the
        grid-current point (a swing of the whole bias) at +21 dB. */
    static double gridSwingPerUnit (double driveDb) noexcept   { return 0.5 * dbToGain (driveDb); }
    static Curve makeCurve (const TubeSettings&, bool withDynamicCorrection);

    /** Static transfer y(x) of the current settings (digital in -> digital out), for the display. */
    static double curveOutput (const Curve&, double x) noexcept;

    /** How much the dynamic bias shift (grid current charging the coupling capacitor) changes the
        level of the alignment tone, as a gain factor. 1 at low drive. */
    static double levelCorrection (TubeType, double driveDb, double bias);

    struct Channel
    {
        double vc = 0.0, zPrev = 0.0;
        bool first = true;
        BiquadState dc;
    };

    /** One sample of the circuit (before the output DC blocker). Shared by process() and the calibration. */
    static double tick (const TriodeTable& tab, Channel& st, double u, double s0, double A, double P0,
                        double dtOverC, double invRs, double invRg, double& residual) noexcept;

    /** Output of tick() at rest (no signal, capacitor at equilibrium): subtracted so the bias control
        never moves the DC level (no thump when it is turned). */
    static double restOutput (const TriodeTable& tab, double s0, double A, double P0) noexcept;

private:
    static Curve makeStaticCurve (const TubeSettings&);
    void settle() noexcept;

    double fs = 192000.0;
    TubeType currentType = TubeType::t12AX7;
    const TriodeTable* table = nullptr;
    std::array<Channel, 2> ch {};
    BiquadCoeffs dcBlock;

    Curve target {};
    Smoother sS0, sScale, sGain, sPlate0, sComp;
    double vcEqPrev = 0.0;
    double distAcc = 0.0, sigAcc = 0.0, peakIn = 0.0, peakDecay = 0.999;
    int accCount = 0;
};
} // namespace slitage::dsp
