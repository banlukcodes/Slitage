#include "Metering.h"

namespace slitage::dsp
{
namespace
{
    /** Step response of the needle at time t (in units of 1 / natural frequency). */
    double stepResponse (double zeta, double t) noexcept
    {
        const double wd = std::sqrt (1.0 - zeta * zeta);
        return 1.0 - std::exp (-zeta * t) * (std::cos (wd * t) + zeta / wd * std::sin (wd * t));
    }
}

double VuBallistics::damping() noexcept
{
    // Overshoot of a second-order system: exp(-zeta pi / sqrt(1 - zeta^2))
    static const double zeta = [] { const double l = std::log (overshoot); return -l / std::sqrt (pi * pi + l * l); }();
    return zeta;
}

double VuBallistics::naturalFrequency() noexcept
{
    static const double wn = []
    {
        // The first time the step response reaches 99 % lies before its peak at pi / wd, where it rises
        // monotonically: find it by bisection, in units of 1 / wn, then scale to the rise time.
        const double zeta = damping();
        double lo = 0.0, hi = pi / std::sqrt (1.0 - zeta * zeta);

        for (int i = 0; i < 100; ++i)
        {
            const double mid = 0.5 * (lo + hi);
            (stepResponse (zeta, mid) < 0.99 ? lo : hi) = mid;
        }

        return 0.5 * (lo + hi) / riseTime;
    }();

    return wn;
}

void VuBallistics::advance (double u, double dt) noexcept
{
    if (! (dt > 0.0))
        return;

    // Exact solution of y'' = wn^2 (u - y) - 2 zeta wn y' over dt with u held (zero-order hold).
    const double zeta = damping(), wn = naturalFrequency();
    const double sigma = zeta * wn, wd = wn * std::sqrt (1.0 - zeta * zeta);
    const double e = std::exp (-sigma * dt), c = std::cos (wd * dt), s = std::sin (wd * dt);
    const double a00 = e * (c + sigma / wd * s), a01 = e * s / wd;
    const double a10 = -e * wn * wn / wd * s, a11 = e * (c - sigma / wd * s);

    const double dy = y - u;
    y = u + a00 * dy + a01 * v;
    v = a10 * dy + a11 * v;

    // The stops: the needle rests against them instead of bouncing.
    if (y < restStop)
    {
        y = restStop;
        v = std::max (0.0, v);
    }
    else if (y > endStop)
    {
        y = endStop;
        v = std::min (0.0, v);
    }
}
} // namespace slitage::dsp
