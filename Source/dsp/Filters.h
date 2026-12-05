#pragma once

#include "Common.h"

namespace slitage::dsp
{
/** Coefficients of a biquad, normalised so that a0 = 1. */
struct BiquadCoeffs
{
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;

    /** Complex response at frequency f (Hz). */
    std::complex<double> response (double f, double fs) const noexcept
    {
        const auto z1 = std::polar (1.0, -twoPi * f / fs);
        const auto z2 = z1 * z1;
        return (b0 + b1 * z1 + b2 * z2) / (1.0 + a1 * z1 + a2 * z2);
    }

    double magnitudeDb (double f, double fs) const noexcept   { return gainToDb (std::abs (response (f, fs))); }

    /** The exact inverse filter (numerator and denominator swapped). Only valid for minimum-phase filters. */
    BiquadCoeffs inverse() const noexcept
    {
        BiquadCoeffs c;
        c.b0 = 1.0 / b0;
        c.b1 = a1 / b0;
        c.b2 = a2 / b0;
        c.a1 = b1 / b0;
        c.a2 = b2 / b0;
        return c;
    }

    /** Cascade of two first-order sections (each with b2 = a2 = 0) as one biquad. */
    static BiquadCoeffs cascadeFirstOrder (const BiquadCoeffs& x, const BiquadCoeffs& y) noexcept
    {
        BiquadCoeffs c;
        c.b0 = x.b0 * y.b0;
        c.b1 = x.b0 * y.b1 + x.b1 * y.b0;
        c.b2 = x.b1 * y.b1;
        c.a1 = x.a1 + y.a1;
        c.a2 = x.a1 * y.a1;
        return c;
    }
};

/** Transposed direct form II state (double precision, so low corner frequencies at high sample rates stay accurate). */
struct BiquadState
{
    double z1 = 0.0, z2 = 0.0;

    double process (const BiquadCoeffs& c, double x) noexcept
    {
        const double y = c.b0 * x + z1;
        z1 = c.b1 * x - c.a1 * y + z2;
        z2 = c.b2 * x - c.a2 * y;
        return y;
    }

    void reset() noexcept   { z1 = z2 = 0.0; }
};

/** Direct form I state: the last two inputs and outputs. Unlike the transposed form, the state does not
    depend on the coefficients, so a filter and its inverse that change their coefficients at the same
    moments still cancel exactly (used for the emphasis). */
struct BiquadStateDf1
{
    double x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0;

    double process (const BiquadCoeffs& c, double x) noexcept
    {
        const double y = c.b0 * x + c.b1 * x1 + c.b2 * x2 - c.a1 * y1 - c.a2 * y2;
        x2 = x1;
        x1 = x;
        y2 = y1;
        y1 = y;
        return y;
    }

    /** The state after an identity filter: the last two samples went through unchanged. */
    void passed (double last, double beforeLast) noexcept
    {
        x1 = y1 = last;
        x2 = y2 = beforeLast;
    }

    void reset() noexcept   { x1 = x2 = y1 = y2 = 0.0; }
};

/** Filter designs: RBJ "Audio EQ Cookbook" biquads and bilinear transforms of first-order analogue prototypes. */
namespace design
{
    inline BiquadCoeffs normalise (double b0, double b1, double b2, double a0, double a1, double a2) noexcept
    {
        BiquadCoeffs c;
        c.b0 = b0 / a0;
        c.b1 = b1 / a0;
        c.b2 = b2 / a0;
        c.a1 = a1 / a0;
        c.a2 = a2 / a0;
        return c;
    }

    inline BiquadCoeffs lowpass (double fs, double f, double q) noexcept
    {
        const double w = twoPi * std::min (f, 0.49 * fs) / fs, cw = std::cos (w), alpha = std::sin (w) / (2.0 * q);
        return normalise ((1.0 - cw) * 0.5, 1.0 - cw, (1.0 - cw) * 0.5, 1.0 + alpha, -2.0 * cw, 1.0 - alpha);
    }

    inline BiquadCoeffs highpass (double fs, double f, double q) noexcept
    {
        const double w = twoPi * f / fs, cw = std::cos (w), alpha = std::sin (w) / (2.0 * q);
        return normalise ((1.0 + cw) * 0.5, -(1.0 + cw), (1.0 + cw) * 0.5, 1.0 + alpha, -2.0 * cw, 1.0 - alpha);
    }

    inline BiquadCoeffs peak (double fs, double f, double q, double gainDb) noexcept
    {
        const double A = std::pow (10.0, gainDb / 40.0), w = twoPi * f / fs;
        const double cw = std::cos (w), alpha = std::sin (w) / (2.0 * q);
        return normalise (1.0 + alpha * A, -2.0 * cw, 1.0 - alpha * A, 1.0 + alpha / A, -2.0 * cw, 1.0 - alpha / A);
    }

    inline BiquadCoeffs lowShelf (double fs, double f, double q, double gainDb) noexcept
    {
        const double A = std::pow (10.0, gainDb / 40.0), w = twoPi * f / fs;
        const double cw = std::cos (w), alpha = std::sin (w) / (2.0 * q), sa = 2.0 * std::sqrt (A) * alpha;
        return normalise (A * ((A + 1.0) - (A - 1.0) * cw + sa),
                          2.0 * A * ((A - 1.0) - (A + 1.0) * cw),
                          A * ((A + 1.0) - (A - 1.0) * cw - sa),
                          (A + 1.0) + (A - 1.0) * cw + sa,
                          -2.0 * ((A - 1.0) + (A + 1.0) * cw),
                          (A + 1.0) + (A - 1.0) * cw - sa);
    }

    inline BiquadCoeffs highShelf (double fs, double f, double q, double gainDb) noexcept
    {
        const double A = std::pow (10.0, gainDb / 40.0), w = twoPi * f / fs;
        const double cw = std::cos (w), alpha = std::sin (w) / (2.0 * q), sa = 2.0 * std::sqrt (A) * alpha;
        return normalise (A * ((A + 1.0) + (A - 1.0) * cw + sa),
                          -2.0 * A * ((A - 1.0) + (A + 1.0) * cw),
                          A * ((A + 1.0) + (A - 1.0) * cw - sa),
                          (A + 1.0) - (A - 1.0) * cw + sa,
                          2.0 * ((A - 1.0) - (A + 1.0) * cw),
                          (A + 1.0) - (A - 1.0) * cw - sa);
    }

    /** First-order analogue H(s) = (nb1 s + nb0) / (na1 s + na0) by the bilinear transform,
        pre-warped so that frequency fw (Hz) maps exactly. */
    inline BiquadCoeffs firstOrder (double fs, double nb0, double nb1, double na0, double na1, double fw) noexcept
    {
        const double wa = twoPi * std::min (fw, 0.45 * fs);
        const double K = wa / std::tan (wa / (2.0 * fs));
        return normalise (nb0 + nb1 * K, nb0 - nb1 * K, 0.0, na0 + na1 * K, na0 - na1 * K, 0.0);
    }

    /** First-order high-pass at f. */
    inline BiquadCoeffs firstOrderHighpass (double fs, double f) noexcept
    {
        const double tau = 1.0 / (twoPi * f);
        return firstOrder (fs, 0.0, tau, 1.0, tau, f);
    }

    /** Shelf defined by two time constants: H(s) = (1 + s tz) / (1 + s tp). */
    inline BiquadCoeffs timeConstantShelf (double fs, double tz, double tp) noexcept
    {
        const double fw = 1.0 / (twoPi * std::sqrt (tz * tp));
        return firstOrder (fs, 1.0, tz, 1.0, tp, fw);
    }
} // namespace design
} // namespace slitage::dsp
