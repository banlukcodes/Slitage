#pragma once

#include "Common.h"
#include "Filters.h"

#include <array>
#include <atomic>
#include <vector>

namespace slitage::dsp
{
//==============================================================================
/** The tape formulations of the compact cassette (IEC 60094 types). */
enum class TapeType { typeI = 0, typeII, typeIV };
inline constexpr int numTapeTypes = 3;

/** What the tape changes.

    - Replay equalisation (IEC 60094): 3180 µs and 120 µs for Type I, 3180 µs and 70 µs for Types II
      and IV. The 70 µs replay gives less treble lift, so less hiss.
    - MOL (400 Hz, where the 3rd harmonic reaches 3 %) and SOL (the highest 10 kHz output), in dB re the
      Dolby level (200 nWb/m): the middle of the measured range of each type in the table "Measured
      performance characteristics" of the Wikipedia article "Compact Cassette tape types and
      formulations" (Type I: six tapes, Type II: five, Type IV: two).
    - The model is calibrated to them (Tests/DspTests --calibrate): fieldScale sets how hard the
      reference level magnetises the tape, which places the MOL; the record equalisation's time
      constant sets how hard the treble does, which places the SOL. */
struct TapeTypeSpec
{
    const char* name;           // "Type I"
    const char* material;       // "ferric"
    double replayTau;           // replay equalisation, high-frequency time constant (s)
    double molDb, solDb;        // targets, dB re 200 nWb/m
    double fieldScale;          // field per digital unit at REC LEVEL 0 dB (calibrated)
    double recordTau;           // record equalisation, high-frequency time constant (s, calibrated)
};

const TapeTypeSpec& tapeTypeSpec (TapeType) noexcept;

//==============================================================================
/** The machines the tape plays on. */
enum class Deck { studio = 0, home, portable };
inline constexpr int numDecks = 3;

/** What the deck changes: the record/replay frequency response at a low level (its -3 dB points) and
    the speed variations, weighted RMS as in IEC 60386 / DIN 45507 / AES6.

    - Studio, a three-head deck: 20 Hz - 20 kHz (Yamaha KX-690: 20 Hz - 21 kHz +-3 dB with metal tape,
      K-903: 20 Hz - 19 kHz); 0.035 % WRMS (Harman Kardon CD 491: 0.025 %, Hitachi: 0.032 %, Yamaha
      KX-690 and Harman Kardon CD 401: 0.04 %).
    - Home, a two-head deck: 30 Hz - 15 kHz (TEAC W-1200: 30 Hz - 15 kHz +-4 dB with Type II tape);
      0.06 % WRMS (Harman Kardon TD 192: 0.05 %, TEAC: 0.06 %, JVC TD-W254: 0.08 %).
    - Portable, a personal player: 40 Hz - 11 kHz (Mulann B-1000: 40 Hz - 11 kHz); 0.3 % WRMS
      (Mulann B-1000: 0.3 %, Radio Shack: below 0.25 %, Optimus: below 0.35 %). */
struct DeckSpec
{
    const char* name;
    double lowHz, highHz;       // -3 dB points of the response
    double wowFlutterWrms;      // fraction (0.0006 = 0.06 %)
};

const DeckSpec& deckSpec (Deck) noexcept;

//==============================================================================
/** Calibration of the model. Normalised Jiles-Atherton constants: fields in units of the anhysteretic
    shape parameter a, magnetisation in units of the saturation Ms. */
struct TapeTuning
{
    static constexpr double alpha = 0.0255;      // inter-domain coupling (alpha * Ms / a)
    static constexpr double k = 0.75;            // pinning / coercivity (k / a)
    static constexpr double cNominal = 0.90;     // reversibility at nominal bias
    static constexpr double cOver = 0.985;       // ... fully over-biased (close to anhysteretic)
    static constexpr double cUnder = 0.55;       // ... strongly under-biased (wide loop)
    static constexpr double tableScale = 2.4;    // the field scale the tone table is simulated with

    static constexpr double speed = 0.047625;           // tape speed, m/s (1 7/8 ips)
    static constexpr double lowTau = 3180.0e-6;         // record and replay equalisation, low-frequency time constant (s)
    // The record equalisation's treble lift, limited to +36 dB. It stands for all that makes the treble
    // saturate sooner than the bass: the record amplifier's lift and the coating's short-wavelength
    // losses that it makes up for. +24 dB is not enough to bring any of the three tapes down to its SOL;
    // with +36 dB every tape reaches its SOL with a time constant on the treble side of the curve.
    static constexpr double maxRecordBoost = 63.1;
    static constexpr double maxLowBoost = 7.94;         // its bass lift (3180 µs) is limited to +18 dB,
    static constexpr double maxReplayBoost = 7.94;      // the replay equaliser's treble lift to +18 dB
    static constexpr double inputHighpassHz = 5.0;      // the record amplifier's coupling (keeps DC off the tape)

    /** The record path ends at the top of the audio band: an 8th-order Butterworth lowpass at 24 kHz before
        the tape (-0.2 dB at 20 kHz). The tape then gets the same band at every sample rate; a cassette's own
        response ends well below it, and above it the treble lift would only spend time on what nobody hears. */
    static constexpr double recordBandHz = 24000.0;

    static constexpr double delaySeconds = 0.010;              // centre of the wow/flutter delay (reported as latency)
    static constexpr double lowLatencyDelaySeconds = 0.0015;   // ... in low-latency mode
    static constexpr double maxWow = 0.025;                    // extra peak speed deviation at WOW 100 % (2.5 %)
    static constexpr double maxFlutter = 0.006;                // ... at FLUTTER 100 % (0.6 %)

    // Track geometry of a stereo cassette: the two tracks of a side lie next to each other, so a mono head
    // (1.5 mm) reads both. Each is about 0.6 mm wide, their centres about 0.9 mm apart.
    static constexpr double trackWidth = 0.6e-3;               // m
    static constexpr double trackPitch = 0.9e-3;               // m
    static constexpr double maxAzimuthArcmin = 30.0;

    /** The azimuth also moves while the tape plays: tape slit with a wavy edge wanders through the guides.
        Typical peak-to-peak variations are about 2 arc minutes (AES); here a smooth random wander with
        an RMS of 0.5' and a correlation time of about a second. */
    static constexpr double azimuthWanderArcmin = 0.5;

    /** Wear: the tape's distance from the head grows. WEAR 100 % is a mean spacing of 0.5 µm (about -6 dB
        at 10 kHz), plus dropouts: about two a second, 10 - 150 ms long, 0.5 - 4 µm deep. */
    static constexpr double maxWearSpacing = 0.5e-6;           // m
    static constexpr double dropoutRate = 2.0;                 // per second at WEAR 100 %
    static constexpr double dropoutMinSeconds = 0.010, dropoutMaxSeconds = 0.150;
    static constexpr double dropoutMinSpacing = 0.5e-6, dropoutMaxSpacing = 4.0e-6;

    /** The spacing loss exp(-2 pi d / lambda) (Wallace, 54.6 d / lambda dB) is a first-order lowpass in the
        model, with its -3 dB point at spacingCutoff * v / (2 pi d): within 0.7 dB down to -12 dB. */
    static constexpr double spacingCutoff = 0.368;

    /** Extra peak speed deviation for the WOW and FLUTTER controls (0..1), on top of the deck's own. A
        square law gives the lower half of each control the fine steps. */
    static double wowDeviation (double w) noexcept       { w = std::clamp (w, 0.0, 1.0); return maxWow * w * w; }
    static double flutterDeviation (double f) noexcept   { f = std::clamp (f, 0.0, 1.0); return maxFlutter * f * f; }
};

//==============================================================================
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

    /** Moves the field to h and returns the magnetisation. Runge-Kutta steps along the field of at most
        0.2 near zero, where the curves bend most, and a tenth of the field further out, where they are
        smoother: within 1e-3 of the saturation of a solution with steps of 0.002 (Tests/DspTests).
        Fields beyond 50 are limited softly to 100, where the tape is saturated anyway.

        It also gives the magnetisation's mean over the sample (mean): the field moves in a straight line
        from one sample to the next, and the area under the magnetisation on the way, divided by the
        field's change, is what a continuous tape would give averaged over the sample. That average is
        a lowpass before the sampling: the harmonics of a saturated tape that lie above half the rate
        fold back into the audio band about 30 dB weaker than with the value at the end. */
    double process (double h, const Params&) noexcept;

    /** Two independent tapes at once (the stereo channels): exactly what process() gives each, with
        their steps interleaved so the processor works on both at the same time. The new magnetisations
        are in a.m and b.m, their means over the sample in a.mean and b.mean. */
    static void processPair (Hysteresis& a, double ha, Hysteresis& b, double hb, const Params&) noexcept;

    void reset() noexcept   { m = 0.0; hPrev = 0.0; mean = 0.0; }

    double m = 0.0, hPrev = 0.0, mean = 0.0;

    /** Langevin function and its derivative. */
    static double langevin (double x) noexcept;
    static double langevinDeriv (double x) noexcept;

    /** dM/dH at magnetisation m and field h, moving in the direction delta (+1 or -1). */
    static double slope (double m, double h, double delta, const Params&) noexcept;
};

//==============================================================================
struct TapeSettings
{
    TapeType type = TapeType::typeI;
    Deck deck = Deck::home;
    double driveDb = 0.0;        // record level relative to the reference (0 dB = 200 nWb/m)
    double bias = 0.0;           // -1 = under-biased ... 0 = nominal ... +1 = over-biased
    double wow = 0.0;            // 0..1, on top of the deck's own
    double flutter = 0.0;        // 0..1, on top of the deck's own
    double hissDb = -120.0;      // hiss of one pass at REC LEVEL 0 dB (dBFS RMS); -120 or lower = off
    double wear = 0.0;           // 0..1
    double azimuthArcmin = 0.0;  // -30 ... +30 arc minutes
    int generations = 1;         // 1 = the original, 2 = a copy of it, ... 5

    /** Calibration: where 0 dB (200 nWb/m) sits, relative to -18 dBFS. The hiss stays at its level in dBFS. */
    double calibrationDb = 0.0;
};

//==============================================================================
/** Slow and fast speed variations of a transport. */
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

    /** The weighted RMS speed deviation per unit of peak deviation of the wow and of the flutter (IEC 60386
        weighting, see weighting()). */
    static double wowWeightedRms() noexcept;
    static double flutterWeightedRms() noexcept;

    /** The weighting of speed variations (IEC 60386 / DIN 45507 / AES6): 0 dB at 4 Hz, falling about
        6 dB per octave on either side. Approximated by a second-order band-pass at 4 Hz with Q = 2/3
        (-3 dB at 2 and 8 Hz). */
    static double weighting (double f) noexcept;

private:
    struct Osc
    {
        double freq = 1.0, share = 1.0, wander = 0.0;
        double re = 1.0, im = 0.0, cr = 1.0, ci = 0.0;   // the phasor and its rotation per sample
    };

    void tune (Osc&) noexcept;

    std::array<Osc, 3> wow {};
    std::array<Osc, 4> flutter {};
    double fs = 48000.0, wanderCoeff = 0.0, wanderGain = 0.0;
    int counter = 0;
    uint64_t seed = 1;
    Random rng;
};

//==============================================================================
/** Short losses of contact between the tape and the head: Poisson events, each a raised-cosine rise and
    fall of the spacing. Both tracks lose contact, one a little more than the other. */
class Dropouts
{
public:
    void prepare (double sampleRate, uint64_t seed);
    void reset();

    /** Advances one sample. rate: events per second. Returns the extra spacing of each track (m). */
    void next (double rate, double& left, double& right) noexcept;

private:
    struct Event { double pos = 1.0, step = 0.0, depth = 0.0, left = 0.0, right = 0.0; };
    std::array<Event, 4> events {};
    double fs = 48000.0;
    uint64_t seed = 1;
    Random rng;
};

//==============================================================================
/** The cassette at the oversampled rate: for each generation a record/replay pass (record equalisation,
    magnetic hysteresis, replay equalisation, hiss, the deck's losses, head bump and low-frequency cut),
    then the replay of the last tape (wear and dropouts, azimuth) and the transports' wow and flutter. */
class TapeStage
{
public:
    static constexpr int maxGenerations = 5;

    void prepare (double sampleRate, double baseSampleRate, int numChannels);
    void reset();

    /** Call once per block before process(). A new type, deck or number of generations resets the
        passes, so the caller fades the stage out first. */
    void setSettings (const TapeSettings&) noexcept;

    /** In-place processing. The wow/flutter delay always runs (with no modulation when the stage is
        off) so the latency does not change when the stage is switched on or off. */
    void process (float* const* data, int numChannels, int numSamples, const float* wetRamp) noexcept;

    /** Low latency: the wow/flutter delay is centred on 1.5 ms instead of 10 ms, and the wow is limited
        (softly) to what that delay can hold. Can be called before prepare(); after it, the delay line
        is cleared, so the caller mutes first. */
    void setLowLatency (bool) noexcept;

    /** The centre of the wow/flutter delay in samples at the stage's rate, now and in either mode. */
    int getDelaySamples() const noexcept                  { return delaySamples; }
    int getDelaySamplesFor (bool low) const noexcept      { return low ? lowDelay : fullDelay; }

    /** The largest delay offset (s) the wow and flutter reached since the last call (for the tests). */
    double takePeakOffset() noexcept                      { const double p = peakOffset; peakOffset = 0.0; return p; }

    /** The peak speed deviations of each transport (0.01 = 1 %): the deck's own and the controls', the
        wow after the limit of the delay. */
    double getWowDeviation() const noexcept               { return target.wow; }
    double getFlutterDeviation() const noexcept           { return target.flutter; }

    /** The rate the stage runs at (the oversampled rate). */
    double getSampleRate() const noexcept                 { return fs; }

    //==============================================================================
    // For the display and the tests

    /** Level compensation and harmonic distortion of the reference tone (1 kHz at 0 dB), from a table
        simulated once with the full hysteresis model. */
    struct ToneInfo { double comp, thd; };
    static ToneInfo toneInfo (TapeType, double driveDb, double bias) noexcept;

    /** Gain of the record equalisation at f (dB). */
    static double recordEqualisationDb (TapeType, double f);

    /** The shape of the hiss at f (dB re 1 kHz): the replay equalisation's treble lift and bass cut. */
    static double hissShapeDb (TapeType, double f);

    /** Magnitude (dB) of one record/replay pass at a low level: the deck's response, head bump and bias tilt. */
    static double responseDb (Deck, double bias, double f);

    /** The speed variations of one transport, weighted RMS (fraction), for these peak deviations. */
    static double weightedRms (double wowDeviation, double flutterDeviation) noexcept;

    /** The peak flutter of a deck's own transport. The deck's weighted figure lies in the flutter (the
        capstan and the motor, near the weighting's peak); the wow comes from the WOW control. */
    static double deckFlutterDeviation (Deck) noexcept;

    /** Spacing loss of the replay (Wallace): exact (dB, negative), and the model's lowpass. */
    static double spacingLossDb (double spacing, double f) noexcept;
    static double spacingCutoffHz (double spacing) noexcept;

    /** Azimuth error: the loss across one track (dB, negative) and the time offset between the tracks (s). */
    static double azimuthLossDb (double arcmin, double f) noexcept;
    static double azimuthDelaySeconds (double arcmin) noexcept;

    static double reversibility (double bias) noexcept;

private:
    struct Filters
    {
        BiquadCoeffs input, pre, de, hiss, loss, tilt, bump, dip, lowCut;
        std::array<BiquadCoeffs, 4> band;   // the record path's band limit (TapeTuning::recordBandHz)
        double norm = 1.0;
        double delaySamples = 0.0;          // one pass's phase delay at 3 kHz, in samples at the stage's rate
    };

    /** The deck's corner frequencies, found so that the pass is 3 dB down at the deck's limits. */
    struct DeckFit { double lossHz = 15000.0, lowCutHz = 30.0; };
    static DeckFit fitDeck (Deck, double fs);
    static Filters designFilters (TapeType, const DeckFit&, double bias, double fs);

    struct Pass
    {
        Hysteresis hyst;
        BiquadState input, pre, de, hiss, loss, tilt, bump, dip, lowCut;
        std::array<BiquadState, 4> band;
        Random noise;

        void reset() noexcept;

        /** The record side: the field the head writes for the input x. */
        double record (const Filters&, double x, double hScale) noexcept;

        /** The replay side, from the tape's magnetisation m. */
        double replay (const Filters&, double m, double comp, double hissGain) noexcept;

        double run (const Filters&, double x, double hScale, double comp, const Hysteresis::Params&, double hissGain) noexcept;
    };

    struct Channel
    {
        std::array<Pass, maxGenerations> pass;
        double spacing = 0.0;               // the replay's spacing lowpass
        std::array<double, 32> azimuth {};  // the last samples, for the azimuth's moving average
        int azPos = 0;
        std::vector<float> delay;
    };

    void resetPasses() noexcept;
    double azimuthWander() noexcept;

    double fs = 192000.0, baseRate = 48000.0;
    TapeSettings settings;
    Filters filters;
    std::array<DeckFit, numDecks> fits {};
    std::array<Channel, 2> ch;
    std::array<WowFlutter, maxGenerations> wf;
    Dropouts dropouts;
    int delaySamples = 0, fullDelay = 0, lowDelay = 0, delaySize = 0, writePos = 0;
    bool lowLatency = false;
    double peakOffset = 0.0;
    bool stageActive = false;
    bool needsDesign = true;    // filters and hiss calibration must be (re)computed

    struct Target
    {
        double hScale = 1.0, comp = 1.0, c = TapeTuning::cNominal, hiss = 0.0, wow = 0.0, flutter = 0.0;
        double azimuth = 0.0, wear = 0.0;
    };

    Target target;
    Smoother sH, sComp, sC, sHiss, sWow, sFlutter, sAzimuth, sWear;
    double noisePathGain = 1.0, offsetLimit = 0.0;

    // The passes' phase delay at 3 kHz (samples): the delay line is read that much earlier, so the tape
    // lines up with the dry signal for the mix
    double passDelay = 0.0;

    // The azimuth's slow wander: two one-pole stages driven by noise, every 32 samples
    Random wanderRng;
    double wander1 = 0.0, wander2 = 0.0, wanderCoeff = 0.0, wanderGain = 0.0, wanderNorm = 1.0, wanderNow = 0.0;
    int wanderCounter = 0;
};
} // namespace slitage::dsp
