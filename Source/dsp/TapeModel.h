#pragma once

#include "Common.h"
#include "Filters.h"

#include <array>
#include <atomic>
#include <vector>

namespace slitage::dsp
{
enum class TapeSpeed { ips1_875 = 0, ips3_75, ips7_5, ips15, ips30 };
constexpr int numTapeSpeeds = 5;

/** What changes with tape speed. Equalisation time constants follow IEC 60094 / NAB / AES; the
    reproduce losses, head bump and low-frequency contour are typical measured values for each speed. */
struct TapeSpeedSpec
{
    const char* name;
    double ips;
    double tauHF;      // record/reproduce equalisation, high-frequency time constant (s)
    double tauLF;      // low-frequency time constant (s), 0 = none
    double lossF3;     // -3 dB point of the reproduce losses (spacing + gap) (Hz)
    double bumpHz, bumpDb, bumpQ;   // head bump (contour effect)
    double dipHz, dipDb;            // the ripple above the bump
    double lowCutHz;                // low-frequency contour loss
};

const TapeSpeedSpec& tapeSpeedSpec (TapeSpeed) noexcept;

/** Calibration of the magnetic model. Normalised Jiles-Atherton constants: fields in units of
    the anhysteretic shape parameter a, magnetisation in units of the saturation Ms. */
struct TapeTuning
{
    static constexpr double alpha = 0.0255;      // inter-domain coupling (alpha * Ms / a)
    static constexpr double k = 0.75;            // pinning / coercivity (k / a)
    static constexpr double cNominal = 0.90;     // reversibility at nominal bias
    static constexpr double cOver = 0.985;       // ... fully over-biased (close to anhysteretic)
    static constexpr double cUnder = 0.55;       // ... strongly under-biased (wide loop)
    static constexpr double inputScale = 2.4;    // field per digital unit at drive 0 dB
    static constexpr double delaySeconds = 0.010;  // centre of the wow/flutter delay (reported as latency)
    static constexpr double lowLatencyDelaySeconds = 0.0015;   // ... in low-latency mode
    static constexpr double maxWow = 0.025;      // peak speed deviation at 100 % (2.5 %)
    static constexpr double maxFlutter = 0.006;  // (0.6 %)

    /** Peak speed deviation for the Wow and Flutter controls (0..1). A square law gives the lower half
        of each control the fine steps that real machines need (a good machine: well below 0.1 %). */
    static double wowDeviation (double w) noexcept       { w = std::clamp (w, 0.0, 1.0); return maxWow * w * w; }
    static double flutterDeviation (double f) noexcept   { f = std::clamp (f, 0.0, 1.0); return maxFlutter * f * f; }
};

/** Jiles-Atherton hysteresis (D. C. Jiles and D. L. Atherton, "Theory of ferromagnetic hysteresis",
    J. Magn. Magn. Mater. 61, 1986), solved per sample with 4th-order Runge-Kutta, as in J. Chowdhury,
    "Real-time physical modelling for analog tape machines", DAFx 2019. Normalised units. */
class Hysteresis
{
public:
    struct Params
    {
        double alpha = TapeTuning::alpha, k = TapeTuning::k, c = TapeTuning::cNominal;
    };

    double process (double h, const Params&) noexcept;
    void reset() noexcept   { m = 0.0; hPrev = 0.0; }

    double m = 0.0, hPrev = 0.0;

    /** Langevin function and its derivative. */
    static double langevin (double x) noexcept;
    static double langevinDeriv (double x) noexcept;

private:
    static double slope (double m, double h, double delta, const Params&) noexcept;
};

struct TapeSettings
{
    TapeSpeed speed = TapeSpeed::ips15;
    double driveDb = 0.0;      // record level relative to the alignment level
    double bias = 0.0;         // -1 = under-biased ... 0 = nominal ... +1 = over-biased
    double wow = 0.0;          // 0..1
    double flutter = 0.0;      // 0..1
    double hissDb = -120.0;    // noise at drive 0 dB (dBFS RMS); -120 or lower = off

    /** Calibration: where 0 VU sits, relative to -18 dBFS (see TubeSettings). The hiss stays at its
        level in dBFS. */
    double calibrationDb = 0.0;
};

/** Slow and fast speed variations of the transport, shared by all tracks of the tape. */
class WowFlutter
{
public:
    void prepare (double sampleRate, uint64_t seed);
    void reset();

    /** Returns the delay offset in seconds (positive = later). Deviations are peak speed deviations (0.01 = 1 %). */
    double next (double wowDeviation, double flutterDeviation) noexcept;

    /** The largest delay offset (s) per unit of peak speed deviation of the wow and of the flutter: the
        offset never exceeds wowSpan() * wow + flutterSpan() * flutter. */
    static double wowSpan() noexcept;
    static double flutterSpan() noexcept;

private:
    struct Osc
    {
        double freq = 1.0, weight = 1.0, phase = 0.0, wander = 0.0;
    };

    std::array<Osc, 3> wow {};
    std::array<Osc, 4> flutter {};
    double fs = 48000.0, wanderCoeff = 0.0, wanderGain = 0.0;
    double wowWeightSum = 1.0, flutterWeightSum = 1.0;
    int counter = 0;
    Random rng;
};

/** The tape stage at the oversampled rate: record equalisation, magnetic hysteresis, hiss,
    reproduce equalisation, reproduce losses, head bump and wow & flutter. */
class TapeStage
{
public:
    void prepare (double sampleRate, double baseSampleRate, int numChannels);
    void reset();

    /** Call once per block before process(). Changing the speed resets the filters, so the caller
        fades the stage out first. */
    void setSettings (const TapeSettings&) noexcept;

    /** In-place processing. The wow/flutter delay always runs (with no modulation when the stage
        is off) so the latency does not change when the stage is switched on or off. */
    void process (float* const* data, int numChannels, int numSamples, const float* wetRamp) noexcept;

    /** Low latency: the wow/flutter delay is centred on 1.5 ms instead of 10 ms, and the wow is limited
        (softly) to what that delay can hold: up to about 0.5 % peak deviation instead of 2.5 %. Can be
        called before prepare(); after it, the delay line is cleared, so the caller mutes first. */
    void setLowLatency (bool) noexcept;

    /** The centre of the wow/flutter delay in samples at the stage's rate, now and in either mode. */
    int getDelaySamples() const noexcept                  { return delaySamples; }
    int getDelaySamplesFor (bool low) const noexcept      { return low ? lowDelay : fullDelay; }

    /** The largest delay offset (s) the wow and flutter reached since the last call (for the tests). */
    double takePeakOffset() noexcept                      { const double p = peakOffset; peakOffset = 0.0; return p; }

    /** The peak speed deviations the stage runs with (0.01 = 1 %): the wow after the low-latency limit. */
    double getWowDeviation() const noexcept               { return target.wow; }
    double getFlutterDeviation() const noexcept           { return target.flutter; }

    /** The rate the stage runs at (the oversampled rate). */
    double getSampleRate() const noexcept                 { return fs; }

    struct Meter
    {
        std::atomic<float> inputRmsDb { -120.0f };   // stage input, dBFS RMS (300 ms)
        std::atomic<float> peakField { 0.0f };       // peak |h|
    };

    Meter meter;

    //==============================================================================
    // For the display and the tests

    /** Level compensation and harmonic distortion of the alignment tone (1 kHz, -18 dBFS RMS),
        from a table simulated once with the full hysteresis model. */
    struct ToneInfo { double comp, thd; };
    static ToneInfo toneInfo (double driveDb, double bias) noexcept;

    /** Gain of the record pre-emphasis at f (dB). */
    static double preEmphasisDb (TapeSpeed, double f);

    /** Magnitude (dB) of the linear reproduce chain (losses, head bump, contour, bias tilt) at f. */
    static double reproduceResponseDb (TapeSpeed, double bias, double f);

    /** One steady-state hysteresis loop for a 1 kHz sine at the given level: pairs of (h, m). */
    static void computeLoop (double driveDb, double bias, std::vector<float>& h, std::vector<float>& m, int points = 256);

    static double reversibility (double bias) noexcept;

private:
    struct Filters
    {
        BiquadCoeffs pre, de, loss, tilt, bump, dip, lowCut;
        double norm = 1.0;
    };

    static Filters designFilters (TapeSpeed, double bias, double fs);

    struct Channel
    {
        Hysteresis hyst;
        BiquadState pre, de, loss, tilt, bump, dip, lowCut;
        std::vector<float> delay;
        Random noise;
    };

    double fs = 192000.0, baseRate = 48000.0;
    TapeSettings settings;
    Filters filters;
    std::array<Channel, 2> ch;
    WowFlutter wf;
    int delaySamples = 0, fullDelay = 0, lowDelay = 0, delaySize = 0, writePos = 0;
    bool lowLatency = false;
    double peakOffset = 0.0;
    bool stageActive = false;
    bool needsDesign = true;    // filters and hiss calibration must be (re)computed

    struct Target { double hScale = 1.0, comp = 1.0, c = TapeTuning::cNominal, hiss = 0.0, wow = 0.0, flutter = 0.0; };
    Target target;
    Smoother sH, sComp, sC, sHiss, sWow, sFlutter;
    double noisePathGain = 1.0;
    double rmsAcc = 0.0, peakH = 0.0, peakDecay = 0.999;
    int accCount = 0;
    float shownRmsDb = -120.0f;
};
} // namespace slitage::dsp
