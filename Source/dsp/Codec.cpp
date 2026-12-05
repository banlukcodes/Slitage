#include "Codec.h"

namespace slitage::dsp
{
namespace
{
    constexpr int baseHops[numCodecBlocks] = { 64, 128, 256, 512, 1024 };

    /** The codec keeps its block lengths in milliseconds, so it sounds the same at every sample rate. */
    int rateFactor (double fs) noexcept   { return fs > 130000.0 ? 4 : (fs > 70000.0 ? 2 : 1); }

    /** Critical-band rate (Zwicker & Terhardt 1980), Bark. */
    double bark (double f) noexcept
    {
        return 13.0 * std::atan (0.00076 * f) + 3.5 * std::atan ((f / 7500.0) * (f / 7500.0));
    }

    /** Threshold in quiet (Terhardt 1979), dB SPL. Capped at 50 dB like practical encoders do,
        so loud high treble is never thrown away just because of the steep rise above 16 kHz. */
    double thresholdInQuietDb (double f) noexcept
    {
        const double k = std::max (f, 20.0) / 1000.0;
        const double ath = 3.64 * std::pow (k, -0.8) - 6.5 * std::exp (-0.6 * (k - 3.3) * (k - 3.3)) + 1.0e-3 * std::pow (k, 4.0);
        return std::min (ath, 50.0);
    }

    /** Spreading function of Schroeder, Atal & Hall (1979), dB. dz = maskee - masker in Bark. */
    double spreadingDb (double dz) noexcept
    {
        const double t = dz + 0.474;
        return 15.81 + 7.5 * t - 17.5 * std::sqrt (1.0 + t * t);
    }

    // The MPEG/AAC power-law quantiser: q = int((|x| / step)^(3/4) + 0.4054), x' = q^(4/3) * step,
    // step = 2^(sf/4) (1.5 dB steps), and an approximate Huffman cost of each value (bits, sign included).
    constexpr int maxQ = 8191;
    constexpr double roundingOffset = 0.4054;
    const double maxQPow43 = std::pow ((double) maxQ - roundingOffset, 4.0 / 3.0);

    struct QuantTables
    {
        std::array<double, maxQ + 1> pow43 {}, cost {};

        QuantTables()
        {
            for (int q = 0; q <= maxQ; ++q)
            {
                pow43[(size_t) q] = std::pow ((double) q, 4.0 / 3.0);
                cost[(size_t) q] = q == 0 ? 0.3 : 2.0 + 1.6 * std::log2 ((double) q);
            }
        }
    };

    const QuantTables& quantTables()
    {
        static const QuantTables t;
        return t;
    }

    // Side information (bits)
    constexpr double bitsPerCodedBand = 5.5;     // scale factor + section data
    constexpr double bitsPerZeroBand = 1.0;
    constexpr double frameHeaderBits = 40.0;     // per 1024 samples, scaled with the block length
    constexpr double channelHeaderBits = 20.0;

    // Psychoacoustic constants
    constexpr double toneMaskingNoiseBase = 14.5;   // dB + Bark (Johnston 1988)
    constexpr double noiseMaskingNoise = 5.5;       // dB (Johnston 1988)
    constexpr double fullScaleSpl = 96.0;           // a full-scale sine plays at 96 dB SPL (MPEG convention)
    constexpr double preEchoLimit = 2.0;            // threshold may rise at most 3 dB per long block (MPEG model 2)
    constexpr double msThreshold = 0.35;            // side share of the energy below which M/S is used
    constexpr double maxJitterSeconds = 0.0015;     // timing error (RMS) at 100 %
    constexpr double meanLossBurst = 2.0;           // frames (Gilbert-Elliott model)

    struct LameBandwidth { double kbps, hz; };

    // LAME's optimum_bandwidth() table (lowpass chosen for a stereo bitrate)
    constexpr LameBandwidth lameTable[] = {
        { 8, 2000 }, { 16, 3700 }, { 24, 3900 }, { 32, 5500 }, { 40, 7000 }, { 48, 7500 }, { 56, 10000 },
        { 64, 11000 }, { 80, 13500 }, { 96, 15100 }, { 112, 15600 }, { 128, 17000 }, { 160, 17500 },
        { 192, 18600 }, { 224, 19400 }, { 256, 19700 }, { 320, 20500 }
    };
}

int codecHop (int blockIndex, double sampleRate) noexcept
{
    return baseHops[std::clamp (blockIndex, 0, numCodecBlocks - 1)] * rateFactor (sampleRate);
}

int codecMaxHop (double sampleRate) noexcept
{
    return codecHop (numCodecBlocks - 1, sampleRate);
}

double codecBlockMs (int blockIndex, double sampleRate) noexcept
{
    return 1000.0 * codecHop (blockIndex, sampleRate) / sampleRate;
}

double autoBandwidthHz (double bitrateKbps, int numChannels) noexcept
{
    // LAME looks the total bit rate up in its table and raises the lowpass by 1.5 for mono
    // (lame_init_params). Between the table's rows the frequency is interpolated (LAME takes the
    // nearest row), so the bit rate can be turned continuously.
    const double kbps = std::max (0.0, bitrateKbps);
    const double monoFactor = numChannels == 1 ? 1.5 : 1.0;
    constexpr int n = (int) (sizeof (lameTable) / sizeof (lameTable[0]));

    if (kbps <= lameTable[0].kbps)
        return std::min (lameTable[0].hz * monoFactor, lameTable[n - 1].hz);

    for (int i = 1; i < n; ++i)
    {
        if (kbps <= lameTable[i].kbps)
        {
            const double t = std::log (kbps / lameTable[i - 1].kbps) / std::log (lameTable[i].kbps / lameTable[i - 1].kbps);
            return std::min ((lameTable[i - 1].hz + t * (lameTable[i].hz - lameTable[i - 1].hz)) * monoFactor, lameTable[n - 1].hz);
        }
    }

    return lameTable[n - 1].hz;
}

//==============================================================================
void CodecLayout::build (int hopSize, double rate)
{
    hop = hopSize;
    frame = 2 * hop;
    sampleRate = rate;
    const int M = hop, N = frame;
    fft = std::make_unique<juce::dsp::FFT> ((int) std::lround (std::log2 ((double) N)));

    // MDCT X[k] = sum w[n] x[n] cos(pi/M (n + n0)(k + 1/2)), n0 = M/2 + 1/2, computed with one complex
    // FFT of length N: X[k] = Re{ e^{-i pi/M n0 (k+1/2)} FFT(w[n] x[n] e^{-i pi n / N})[k] }.
    // The same FFT gives the MDST (imaginary part), so |FFT|^2 is a phase-insensitive power spectrum.
    // Inverse: y[n] = (2 / M) w[n] sum X[k] cos(pi/M (n + n0)(k + 1/2)); the factor 2 (not 1) because the
    // window is applied twice and w[n]^2 + w[n + M]^2 = 1 (Princen-Bradley), so overlap-add gives x exactly.
    const double n0 = 0.5 * M + 0.5;
    analysisTwiddle.resize ((size_t) N);
    synthesisPost.resize ((size_t) N);
    double windowSum = 0.0;

    for (int n = 0; n < N; ++n)
    {
        const double w = std::sin (pi * (n + 0.5) / N);   // sine window (Princen-Bradley condition holds)
        windowSum += w;
        analysisTwiddle[(size_t) n] = std::complex<float> (std::polar (w, -pi * n / N));
        synthesisPost[(size_t) n] = std::complex<float> (std::polar (4.0 * w, pi * (n + n0) / N));
    }

    mdctTwiddle.resize ((size_t) M);
    synthesisPre.resize ((size_t) M);
    lineHz.resize ((size_t) M);

    for (int k = 0; k < M; ++k)
    {
        mdctTwiddle[(size_t) k] = std::polar (1.0, -pi / M * n0 * (k + 0.5));
        synthesisPre[(size_t) k] = std::complex<float> (std::polar (1.0, twoPi * n0 * k / N));
        lineHz[(size_t) k] = (k + 0.5) * rate / N;
    }

    fullScaleBinPower = (0.5 * windowSum) * (0.5 * windowSum);

    // Partitions of about 1/3 Bark (at least one line each)
    partStart.clear();
    lineToPartition.assign ((size_t) M, 0);
    int previous = -1;

    for (int k = 0; k < M; ++k)
    {
        const int index = (int) std::floor (bark (lineHz[(size_t) k]) * 3.0);

        if (index != previous)
        {
            partStart.push_back (k);
            previous = index;
        }

        lineToPartition[(size_t) k] = (int) partStart.size() - 1;
    }

    partStart.push_back (M);
    numPartitions = (int) partStart.size() - 1;
    const int np = numPartitions;
    partBark.assign ((size_t) np, 0.0);
    partAth.assign ((size_t) np, 0.0);

    for (int b = 0; b < np; ++b)
    {
        double z = 0.0, ath = 0.0;

        for (int k = partStart[(size_t) b]; k < partStart[(size_t) b + 1]; ++k)
        {
            z += bark (lineHz[(size_t) k]);
            ath += fullScaleBinPower * std::pow (10.0, (thresholdInQuietDb (lineHz[(size_t) k]) - fullScaleSpl) / 10.0);
        }

        partBark[(size_t) b] = z / (partStart[(size_t) b + 1] - partStart[(size_t) b]);
        partAth[(size_t) b] = ath;
    }

    spread.assign ((size_t) (np * np), 0.0);
    spreadNorm.assign ((size_t) np, 0.0);

    for (int b = 0; b < np; ++b)
        for (int j = 0; j < np; ++j)
        {
            const double db = spreadingDb (partBark[(size_t) b] - partBark[(size_t) j]);
            const double v = db < -60.0 ? 0.0 : std::pow (10.0, db / 10.0);
            spread[(size_t) (b * np + j)] = v;
            spreadNorm[(size_t) b] += v;
        }

    // Scale-factor bands: whole partitions, at least 4 lines (2 for very short blocks)
    const int minWidth = M >= 256 ? 4 : 2;
    bandStart.assign (1, 0);
    int width = 0;

    for (int b = 0; b < np; ++b)
    {
        width += partStart[(size_t) b + 1] - partStart[(size_t) b];

        if (width >= minWidth)
        {
            bandStart.push_back (partStart[(size_t) b + 1]);
            width = 0;
        }
    }

    if (bandStart.back() != M)
    {
        if (bandStart.size() > 1)
            bandStart.back() = M;
        else
            bandStart.push_back (M);
    }

    // Never more bands than the display can hold: merge pairs at the top if needed
    while ((int) bandStart.size() - 1 > CodecFrameInfo::maxBands)
        bandStart.erase (bandStart.end() - 2);

    numBands = (int) bandStart.size() - 1;
}

//==============================================================================
void CodecCore::prepare (int maxHop, int numChannels)
{
    maxHopSize = maxHop;
    numCh = std::clamp (numChannels, 1, 2);
    const auto H = (size_t) maxHop;

    for (auto& c : ch)
    {
        c.frameIn.assign (2 * H, 0.0f);
        c.ready.assign (H, 0.0f);
        c.tail.assign (H, 0.0f);
        c.post.assign (2 * H + 1, 0.0f);

        for (auto* v : { &c.X, &c.power, &c.thrLine, &c.magPrev1, &c.magPrev2, &c.phasePrev1, &c.phasePrev2,
                         &c.thrPrevPart, &c.Xq, &c.lastXq })
            v->assign (H, 0.0);

        for (auto* v : { &c.bandEnergy, &c.bandAllowed, &c.bandNoise })
            v->assign ((size_t) CodecFrameInfo::maxBands + 1, 0.0);

        c.spectrum.assign (H, {});
        c.bandCoded.assign ((size_t) CodecFrameInfo::maxBands + 1, 0);
    }

    fftIn.assign (2 * H, {});
    fftOut.assign (2 * H, {});
    partEnergy.assign (H, 0.0);
    partWeighted.assign (H, 0.0);
    partThr.assign (H, 0.0);
    quantTables();
}

void CodecCore::configure (const CodecLayout& l) noexcept
{
    layout = &l;
    hopPos = 0;
    reservoir = 0.0;
    midSide = lostState = false;
    infoReady = false;

    for (auto& c : ch)
    {
        for (auto* v : { &c.frameIn, &c.ready, &c.tail, &c.post })
            std::fill (v->begin(), v->end(), 0.0f);

        for (auto* v : { &c.X, &c.power, &c.thrLine, &c.magPrev1, &c.magPrev2, &c.phasePrev1, &c.phasePrev2, &c.Xq, &c.lastXq })
            std::fill (v->begin(), v->end(), 0.0);

        std::fill (c.thrPrevPart.begin(), c.thrPrevPart.end(), 1.0e30);
        c.postWrite = 0;
        c.framesSeen = 0;
    }
}

void CodecCore::process (const float* const* in, float* const* out, int numSamples, int alignTo) noexcept
{
    if (layout == nullptr)
        return;

    const int M = layout->hop;
    const int postDelay = std::max (0, alignTo - 2 * M);   // the core itself delays by exactly 2 hops
    const int postSize = (int) ch[0].post.size();

    for (int i = 0; i < numSamples; ++i)
    {
        for (int c = 0; c < numCh; ++c)
        {
            auto& s = ch[(size_t) c];
            s.frameIn[(size_t) (M + hopPos)] = in[c][i];
            const float y = s.ready[(size_t) hopPos];

            if (postDelay == 0)
            {
                out[c][i] = y;
            }
            else
            {
                s.post[(size_t) s.postWrite] = y;
                int r = s.postWrite - postDelay;

                if (r < 0)
                    r += postSize;

                out[c][i] = s.post[(size_t) r];

                if (++s.postWrite >= postSize)
                    s.postWrite = 0;
            }
        }

        if (++hopPos >= M)
        {
            processFrame();
            hopPos = 0;
        }
    }
}

void CodecCore::psychoacoustics (int c) noexcept
{
    // ISO/IEC 11172-3 psychoacoustic model 2 in outline: unpredictability -> tonality per partition,
    // spreading over critical bands, Johnston's tone/noise masking offsets, pre-echo control and the
    // threshold in quiet.
    const auto& L = *layout;
    auto& s = ch[(size_t) c];
    const int M = L.hop, np = L.numPartitions;

    std::fill (partEnergy.begin(), partEnergy.begin() + np, 0.0);
    std::fill (partWeighted.begin(), partWeighted.begin() + np, 0.0);

    for (int k = 0; k < M; ++k)
    {
        const auto& C = s.spectrum[(size_t) k];
        const double mag = std::sqrt (s.power[(size_t) k]);
        const double ph = std::arg (C);
        double unpredictability = 1.0;

        if (s.framesSeen >= 2)
        {
            const double magPred = 2.0 * s.magPrev1[(size_t) k] - s.magPrev2[(size_t) k];
            const double phPred = 2.0 * s.phasePrev1[(size_t) k] - s.phasePrev2[(size_t) k];
            const double dr = mag * std::cos (ph) - magPred * std::cos (phPred);
            const double di = mag * std::sin (ph) - magPred * std::sin (phPred);
            const double denom = mag + std::abs (magPred);
            unpredictability = denom > 1.0e-20 ? std::hypot (dr, di) / denom : 1.0;
        }

        s.magPrev2[(size_t) k] = s.magPrev1[(size_t) k];
        s.magPrev1[(size_t) k] = mag;
        s.phasePrev2[(size_t) k] = s.phasePrev1[(size_t) k];
        s.phasePrev1[(size_t) k] = ph;

        const int b = L.lineToPartition[(size_t) k];
        partEnergy[(size_t) b] += s.power[(size_t) k];
        partWeighted[(size_t) b] += s.power[(size_t) k] * unpredictability;
    }

    ++s.framesSeen;
    const bool longBlock = M >= 512 * rateFactor (L.sampleRate);

    for (int b = 0; b < np; ++b)
    {
        double excitation = 0.0;
        const double* row = L.spread.data() + (size_t) (b * np);

        for (int j = 0; j < np; ++j)
            excitation += row[j] * partEnergy[(size_t) j];

        const double cb = partEnergy[(size_t) b] > 1.0e-30 ? partWeighted[(size_t) b] / partEnergy[(size_t) b] : 1.0;
        const double tonality = std::clamp (-0.299 - 0.43 * std::log (std::max (cb, 1.0e-6)), 0.0, 1.0);
        const double offsetDb = tonality * (toneMaskingNoiseBase + L.partBark[(size_t) b]) + (1.0 - tonality) * noiseMaskingNoise;
        double thr = excitation / L.spreadNorm[(size_t) b] * std::pow (10.0, -offsetDb / 10.0);

        if (longBlock)
            thr = std::min (thr, preEchoLimit * s.thrPrevPart[(size_t) b]);

        // Remembered after the threshold in quiet is applied (as in the AAC model), so digital
        // silence cannot pin the pre-echo limit at zero.
        partThr[(size_t) b] = std::max (thr, L.partAth[(size_t) b]);
        s.thrPrevPart[(size_t) b] = partThr[(size_t) b];
    }

    for (int k = 0; k < M; ++k)
    {
        const int b = L.lineToPartition[(size_t) k];
        s.thrLine[(size_t) k] = partThr[(size_t) b] / (L.partStart[(size_t) b + 1] - L.partStart[(size_t) b]);
    }
}

double CodecCore::quantiseAll (double offsetDb, bool write) noexcept
{
    const auto& L = *layout;
    const auto& Q = quantTables();
    const double scale = std::pow (10.0, offsetDb / 10.0);
    const double blockScale = L.hop / (1024.0 * rateFactor (L.sampleRate));
    double bits = (frameHeaderBits + channelHeaderBits * numCh) * blockScale;

    if (midSide)
        bits += L.numBands;   // one M/S flag per band

    for (int c = 0; c < numCh; ++c)
    {
        auto& s = ch[(size_t) c];

        for (int b = 0; b < L.numBands; ++b)
        {
            const int start = L.bandStart[(size_t) b];
            const int end = std::min (L.bandStart[(size_t) b + 1], bandwidthLine);

            if (start >= bandwidthLine)
            {
                // Above the bandwidth nothing is sent at all
                if (write)
                {
                    for (int k = start; k < L.bandStart[(size_t) b + 1]; ++k)
                        s.Xq[(size_t) k] = 0.0;

                    s.bandNoise[(size_t) b] = 0.0;
                    s.bandCoded[(size_t) b] = 0;
                }

                continue;
            }

            const double energy = s.bandEnergy[(size_t) b];
            const double allowed = s.bandAllowed[(size_t) b] * scale;

            if (energy <= allowed || energy < 1.0e-30)
            {
                // The whole band is masked: it is not coded (a "spectral hole" when it should have been audible)
                bits += bitsPerZeroBand;

                if (write)
                {
                    for (int k = start; k < L.bandStart[(size_t) b + 1]; ++k)
                        s.Xq[(size_t) k] = 0.0;

                    s.bandNoise[(size_t) b] = energy;
                    s.bandCoded[(size_t) b] = 0;
                }

                continue;
            }

            // First guess of the step from the noise of the power-law quantiser,
            // N ~ 4/27 * step^(3/2) * sum sqrt|x|, then refine in 1.5 dB steps until the noise fits.
            double sumSqrt = 0.0, maxAbs = 0.0;

            for (int k = start; k < end; ++k)
            {
                const double ax = std::abs (s.X[(size_t) k]);
                sumSqrt += std::sqrt (ax);
                maxAbs = std::max (maxAbs, ax);
            }

            // The largest value the entropy coder can send (8191) sets the finest step for this band.
            const int sfMin = (int) std::ceil (4.0 * std::log2 (std::max (maxAbs, 1.0e-30) / maxQPow43));
            const double guess = std::pow (27.0 * allowed / (4.0 * std::max (sumSqrt, 1.0e-30)), 2.0 / 3.0);
            int sf = std::max (sfMin, (int) std::floor (4.0 * std::log2 (std::max (guess, 1.0e-30))));
            double noise = 0.0, bandBits = 0.0;

            for (int attempt = 0; attempt < 10; ++attempt)
            {
                const double step = std::exp2 (sf * 0.25), inv = 1.0 / step;
                noise = 0.0;
                bandBits = 0.0;

                for (int k = start; k < end; ++k)
                {
                    const double ax = std::abs (s.X[(size_t) k]);
                    const double a = ax * inv;
                    const int q = std::min (maxQ, (int) (std::sqrt (a * std::sqrt (a)) + roundingOffset));
                    const double rec = Q.pow43[(size_t) q] * step;
                    noise += (ax - rec) * (ax - rec);
                    bandBits += Q.cost[(size_t) q];

                    if (write)
                        s.Xq[(size_t) k] = s.X[(size_t) k] < 0.0 ? -rec : rec;
                }

                if (noise <= allowed || sf <= sfMin)
                    break;

                --sf;
            }

            bits += bandBits + bitsPerCodedBand;

            if (write)
            {
                for (int k = end; k < L.bandStart[(size_t) b + 1]; ++k)
                    s.Xq[(size_t) k] = 0.0;

                bool any = false;

                for (int k = start; k < end && ! any; ++k)
                    any = ! exactly (s.Xq[(size_t) k], 0.0);

                s.bandNoise[(size_t) b] = noise;
                s.bandCoded[(size_t) b] = any ? 1 : 0;
            }
        }
    }

    return bits;
}

void CodecCore::processFrame() noexcept
{
    const auto& L = *layout;
    const int M = L.hop, N = L.frame;
    const double fs = L.sampleRate;

    // ---- analysis: MDCT (+ MDST) and the psychoacoustic model, per channel
    for (int c = 0; c < numCh; ++c)
    {
        auto& s = ch[(size_t) c];

        for (int n = 0; n < N; ++n)
            fftIn[(size_t) n] = L.analysisTwiddle[(size_t) n] * s.frameIn[(size_t) n];

        L.fft->perform (fftIn.data(), fftOut.data(), false);

        for (int k = 0; k < M; ++k)
        {
            const std::complex<double> Y (fftOut[(size_t) k].real(), fftOut[(size_t) k].imag());
            const auto C = Y * L.mdctTwiddle[(size_t) k];
            s.spectrum[(size_t) k] = C;
            s.X[(size_t) k] = C.real();
            s.power[(size_t) k] = std::norm (Y);
        }

        psychoacoustics (c);
        std::copy (s.frameIn.begin() + M, s.frameIn.begin() + N, s.frameIn.begin());
    }

    if (bypassQuantisation)
    {
        midSide = false;

        for (int c = 0; c < numCh; ++c)
            ch[(size_t) c].Xq = ch[(size_t) c].X;
    }
    else
    {
        // ---- clock jitter: one random timing error per frame, the same for all channels
        if (settings.jitter > 0.0)
        {
            const double tau = maxJitterSeconds * settings.jitter * settings.jitter * rng.gaussian();
            const auto stepRot = std::polar (1.0, -twoPi * (fs / N) * tau);
            auto rot = std::polar (1.0, -twoPi * (0.5 * fs / N) * tau);

            for (int k = 0; k < M; ++k)
            {
                for (int c = 0; c < numCh; ++c)
                    ch[(size_t) c].X[(size_t) k] = (ch[(size_t) c].spectrum[(size_t) k] * rot).real();

                rot *= stepRot;
            }
        }

        // ---- bandwidth: lines above the lowpass are never sent (the display still shows what they held)
        double bw = settings.autoBandwidth ? autoBandwidthHz (settings.bitrateKbps, numCh) : settings.bandwidthHz;
        bw = std::clamp (bw, 50.0, 0.5 * fs);
        bandwidthLine = std::clamp ((int) std::lround (bw / (fs / N)), 1, M);
        removedEnergy.fill (0.0);

        for (int b = 0; b < std::min (L.numBands, CodecFrameInfo::maxBands); ++b)
            for (int k = std::max (L.bandStart[(size_t) b], bandwidthLine); k < L.bandStart[(size_t) b + 1]; ++k)
                for (int c = 0; c < numCh; ++c)
                    removedEnergy[(size_t) b] += ch[(size_t) c].X[(size_t) k] * ch[(size_t) c].X[(size_t) k];

        for (int c = 0; c < numCh; ++c)
            for (int k = bandwidthLine; k < M; ++k)
                ch[(size_t) c].X[(size_t) k] = 0.0;

        // ---- joint stereo: mid/side when the channels are similar (as LAME decides it)
        midSide = false;

        if (numCh == 2 && settings.jointStereo)
        {
            double eM = 0.0, eS = 0.0;

            for (int k = 0; k < bandwidthLine; ++k)
            {
                const double a = ch[0].X[(size_t) k], b = ch[1].X[(size_t) k];
                eM += (a + b) * (a + b);
                eS += (a - b) * (a - b);
            }

            midSide = eM + eS > 1.0e-20 && eS / (eM + eS) < msThreshold;

            if (midSide)
            {
                const double r = std::sqrt (0.5);

                for (int k = 0; k < M; ++k)
                {
                    const double a = ch[0].X[(size_t) k], b = ch[1].X[(size_t) k];
                    ch[0].X[(size_t) k] = (a + b) * r;
                    ch[1].X[(size_t) k] = (a - b) * r;

                    // Both get the lower threshold (avoids binaural unmasking of the noise)
                    const double t = std::min (ch[0].thrLine[(size_t) k], ch[1].thrLine[(size_t) k]);
                    ch[0].thrLine[(size_t) k] = ch[1].thrLine[(size_t) k] = t;
                }
            }
        }

        // ---- band energies and the noise each band may carry (MDCT power is half the MCLT power)
        for (int c = 0; c < numCh; ++c)
        {
            auto& s = ch[(size_t) c];

            for (int b = 0; b < L.numBands; ++b)
            {
                double e = 0.0, t = 0.0;

                for (int k = L.bandStart[(size_t) b]; k < L.bandStart[(size_t) b + 1]; ++k)
                {
                    e += s.X[(size_t) k] * s.X[(size_t) k];
                    t += s.thrLine[(size_t) k];
                }

                s.bandEnergy[(size_t) b] = e;
                s.bandAllowed[(size_t) b] = 0.5 * t;
            }
        }

        // ---- rate control: one global offset of the masking threshold so the frame fits the bits
        const double budget = settings.bitrateKbps * 1000.0 * M / fs;
        const double maxReservoir = 3072.0 * numCh * M / (1024.0 * rateFactor (fs));
        const double available = budget + reservoir;
        double lo = -40.0, hi = 90.0, offset;

        if (quantiseAll (lo, false) <= available)
        {
            offset = lo;
        }
        else
        {
            for (int it = 0; it < 12; ++it)
            {
                const double mid = 0.5 * (lo + hi);

                if (quantiseAll (mid, false) <= available)
                    hi = mid;
                else
                    lo = mid;
            }

            offset = hi;
        }

        const double used = quantiseAll (offset, true);
        reservoir = std::clamp (reservoir + budget - used, 0.0, maxReservoir);

        // ---- for the display (before packet loss, which happens "in the network")
        auto& info = lastInfo;
        info.active = true;
        info.numBands = std::min (L.numBands, CodecFrameInfo::maxBands);
        info.sampleRate = fs;
        info.hop = M;
        info.bitsUsed = (float) used;
        info.bitsBudget = (float) budget;
        info.reservoir = (float) reservoir;
        info.offsetDb = (float) offset;
        info.bandwidthHz = (float) bw;
        info.midSide = midSide;

        const double ref = L.fullScaleBinPower;

        for (int b = 0; b < info.numBands; ++b)
        {
            double e = 0.0, t = 0.0, nz = 0.0, dq = 0.0;
            bool coded = false;

            for (int c = 0; c < numCh; ++c)
            {
                const auto& s = ch[(size_t) c];
                e += s.bandEnergy[(size_t) b];
                t += s.bandAllowed[(size_t) b];
                nz += s.bandNoise[(size_t) b];
                coded = coded || s.bandCoded[(size_t) b] != 0;

                // What the decoder gets (mid/side or left/right: the sum of the energies is the same)
                for (int k = L.bandStart[(size_t) b]; k < L.bandStart[(size_t) b + 1]; ++k)
                    dq += s.Xq[(size_t) k] * s.Xq[(size_t) k];
            }

            info.edgeHz[(size_t) b] = (float) (L.bandStart[(size_t) b] * fs / N);
            // The signal as it came in: what is coded plus what the lowpass removed (the sum of the
            // channel energies is the same for left/right and mid/side, so the two can be added)
            info.signalDb[(size_t) b] = (float) powerToDb (2.0 * (e + removedEnergy[(size_t) b]) / numCh / ref, -150.0);
            info.decodedDb[(size_t) b] = (float) powerToDb (2.0 * dq / numCh / ref, -150.0);
            info.maskDb[(size_t) b] = (float) powerToDb (2.0 * t / numCh / ref, -150.0);
            info.noiseDb[(size_t) b] = (float) powerToDb (2.0 * nz / numCh / ref, -150.0);
            info.coded[(size_t) b] = coded ? 1 : 0;
        }

        info.edgeHz[(size_t) info.numBands] = (float) (L.bandStart[(size_t) info.numBands] * fs / N);
    }

    // ---- back to left/right
    if (midSide && numCh == 2)
    {
        const double r = std::sqrt (0.5);

        for (int k = 0; k < M; ++k)
        {
            const double m = ch[0].Xq[(size_t) k], d = ch[1].Xq[(size_t) k];
            ch[0].Xq[(size_t) k] = (m + d) * r;
            ch[1].Xq[(size_t) k] = (m - d) * r;
        }
    }

    // ---- packet loss: bursts from a two-state (Gilbert-Elliott) channel
    bool lost = false;

    if (settings.packetLoss > 0.0 && ! bypassQuantisation)
    {
        // Stationary loss probability p / (p + r) = share. Above 2/3 loss the bursts get longer.
        const double share = std::clamp (settings.packetLoss, 0.0, 0.9);
        double r = 1.0 / meanLossBurst;
        double p = share * r / (1.0 - share);

        if (p > 1.0)
        {
            p = 1.0;
            r = (1.0 - share) / share;
        }

        lostState = lostState ? rng.uniform() >= r : rng.uniform() < p;
        lost = lostState;
    }
    else
    {
        lostState = false;
    }

    for (int c = 0; c < numCh; ++c)
    {
        auto& s = ch[(size_t) c];

        if (lost)
        {
            // Concealment: silence, or the last frame that arrived again
            if (settings.packetRepeat)
                std::copy (s.lastXq.begin(), s.lastXq.begin() + M, s.Xq.begin());
            else
                std::fill (s.Xq.begin(), s.Xq.begin() + M, 0.0);
        }
        else
        {
            std::copy (s.Xq.begin(), s.Xq.begin() + M, s.lastXq.begin());
        }
    }

    lastInfo.lost = lost;

    // ---- synthesis: inverse MDCT, window, overlap-add
    for (int c = 0; c < numCh; ++c)
    {
        auto& s = ch[(size_t) c];

        for (int k = 0; k < M; ++k)
            fftIn[(size_t) k] = (float) s.Xq[(size_t) k] * L.synthesisPre[(size_t) k];

        std::fill (fftIn.begin() + M, fftIn.begin() + N, std::complex<float> {});
        L.fft->perform (fftIn.data(), fftOut.data(), true);   // JUCE scales the inverse by 1/N

        for (int n = 0; n < M; ++n)
            s.ready[(size_t) n] = s.tail[(size_t) n] + (L.synthesisPost[(size_t) n] * fftOut[(size_t) n]).real();

        for (int n = M; n < N; ++n)
            s.tail[(size_t) (n - M)] = (L.synthesisPost[(size_t) n] * fftOut[(size_t) n]).real();
    }

    infoReady = true;
}

//==============================================================================
void CodecStage::prepare (double sampleRate, int maxBlockSize, int numChannels)
{
    fs = sampleRate;
    maxBlock = std::max (1, maxBlockSize);
    numCh = std::clamp (numChannels, 1, 2);
    const int maxHop = codecMaxHop (fs);
    latency = 2 * maxHop;

    for (int b = 0; b < numCodecBlocks; ++b)
        layouts[(size_t) b].build (codecHop (b, fs), fs);

    for (auto& c : cores)
    {
        c.prepare (maxHop, numCh);
        c.setSettings (settings, numCh);
    }

    for (int c = 0; c < 2; ++c)
    {
        dryRing[(size_t) c].assign ((size_t) latency, 0.0f);
        inBuf[(size_t) c].assign ((size_t) maxBlock, 0.0f);
        dryBuf[(size_t) c].assign ((size_t) maxBlock, 0.0f);

        for (int k = 0; k < 2; ++k)
            coreOut[(size_t) k][(size_t) c].assign ((size_t) maxBlock, 0.0f);
    }

    fadeLength = std::max (1, (int) std::lround (0.02 * fs));
    removedMix.setTime (0.01, fs);
    reset();
}

void CodecStage::reset()
{
    for (auto& r : dryRing)
        std::fill (r.begin(), r.end(), 0.0f);

    dryWrite = 0;
    next = -2;
    warmup = 0;
    fade = 0.0;
    coreBlock = { -1, -1 };
    current = -1;
    removedMix.reset (settings.listenRemoved ? 1.0 : 0.0);

    // Start running straight away (a fresh start is silence for the codec too)
    if (enabled)
    {
        const int b = std::clamp (settings.blockIndex, 0, numCodecBlocks - 1);
        cores[0].configure (layouts[(size_t) b]);
        coreBlock[0] = b;
        current = 0;
    }
}

void CodecStage::startTransition (int wanted) noexcept
{
    fade = 0.0;

    if (wanted < 0)
    {
        next = -1;
        warmup = 0;
        return;
    }

    const int k = current == 0 ? 1 : 0;
    cores[(size_t) k].configure (layouts[(size_t) wanted]);
    coreBlock[(size_t) k] = wanted;
    next = k;
    warmup = latency;   // until the new core's output is complete and aligned
}

void CodecStage::setSettings (const CodecSettings& s, bool shouldBeEnabled) noexcept
{
    settings = s;
    enabled = shouldBeEnabled;

    for (auto& c : cores)
        c.setSettings (s, numCh);

    const int wanted = enabled ? std::clamp (s.blockIndex, 0, numCodecBlocks - 1) : -1;
    auto identity = [this] (int src) { return src < 0 ? -1 : coreBlock[(size_t) src]; };

    if (next == -2)
    {
        if (identity (current) != wanted)
            startTransition (wanted);
    }
    else if (identity (next) != wanted && exactly (fade, 0.0))
    {
        // Not fading yet: retarget
        if (identity (current) == wanted)
            next = -2;
        else
            startTransition (wanted);
    }
}

void CodecStage::process (float* const* data, int numChannels, int numSamples) noexcept
{
    numChannels = std::min (numChannels, numCh);

    for (int pos = 0; pos < numSamples; pos += maxBlock)
    {
        const int len = std::min (maxBlock, numSamples - pos);

        // Input copy and the aligned dry signal (delayed by the latency)
        for (int c = 0; c < numChannels; ++c)
        {
            auto& ring = dryRing[(size_t) c];
            int w = dryWrite;

            for (int i = 0; i < len; ++i)
            {
                const float x = data[c][pos + i];
                inBuf[(size_t) c][(size_t) i] = x;
                dryBuf[(size_t) c][(size_t) i] = ring[(size_t) w];
                ring[(size_t) w] = x;

                if (++w >= latency)
                    w = 0;
            }
        }

        dryWrite = (dryWrite + len) % latency;

        for (int c = numChannels; c < 2; ++c)
            std::fill (inBuf[(size_t) c].begin(), inBuf[(size_t) c].begin() + len, 0.0f);

        // Run the cores that are heard or about to be heard
        for (int k = 0; k < 2; ++k)
        {
            if (k != current && k != next)
                continue;

            const float* ins[2] = { inBuf[0].data(), inBuf[1].data() };
            float* outs[2] = { coreOut[(size_t) k][0].data(), coreOut[(size_t) k][1].data() };
            cores[(size_t) k].process (ins, outs, len, latency);
        }

        // Mix: dry / coded / removed, with crossfades between sources
        const double removedTarget = settings.listenRemoved ? 1.0 : 0.0;

        for (int i = 0; i < len; ++i)
        {
            const double rm = removedMix.next (removedTarget);
            double g = 0.0;

            if (next != -2)
            {
                if (warmup > 0)
                    --warmup;
                else
                    fade = std::min (1.0, fade + 1.0 / fadeLength);

                g = fade;
            }

            for (int c = 0; c < numChannels; ++c)
            {
                const double dry = dryBuf[(size_t) c][(size_t) i];

                // "Listen to what is removed" plays dry - decoded; with the codec off nothing is removed.
                auto signal = [&] (int src)
                {
                    const double coded = src < 0 ? dry : (double) coreOut[(size_t) src][(size_t) c][(size_t) i];
                    return coded + rm * ((dry - coded) - coded);
                };

                const double a = signal (current);
                const double out = next != -2 ? a + g * (signal (next) - a) : a;
                data[c][pos + i] = (float) out;
            }

            if (next != -2 && fade >= 1.0)
            {
                current = next;
                next = -2;
                fade = 0.0;
            }
        }

        // Publish the newest frame of the core that is (becoming) audible
        const int shown = (next >= 0 && warmup == 0) ? next : current;

        if (shown >= 0 && cores[(size_t) shown].infoReady)
        {
            cores[(size_t) shown].infoReady = false;
            info.beginWrite() = cores[(size_t) shown].lastInfo;
            info.endWrite();
        }
        else if (shown < 0)
        {
            auto& f = info.beginWrite();

            if (f.active)
            {
                f.active = false;
                info.endWrite();
            }
        }
    }
}
} // namespace slitage::dsp
