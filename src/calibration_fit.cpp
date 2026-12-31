/*
 *  calibration_fit.cpp
 *  PHD Guiding
 *
 *  See calibration_fit.h.
 *
 *  This source code is distributed under the following "BSD" license
 *  Redistribution and use in source and binary forms, with or without
 *  modification, are permitted provided that the following conditions are met:
 *    Redistributions of source code must retain the above copyright notice,
 *     this list of conditions and the following disclaimer.
 *    Redistributions in binary form must reproduce the above copyright notice,
 *     this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 *    Neither the name of Bret McKee, Dad Dog Development,
 *     Craig Stark, Stark Labs nor the names of its
 *     contributors may be used to endorse or promote products derived from
 *     this software without specific prior written permission.
 *
 *  THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 *  AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 *  IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 *  ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
 *  LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 *  CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 *  SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 *  INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 *  CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 *  ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 *  POSSIBILITY OF SUCH DAMAGE.
 *
 */

#include "calibration_fit.h"

#include <algorithm>
#include <cmath>

namespace calibration_fit
{

namespace
{
    // The steps of each of the two passes of the backlash search
    constexpr int BACKLASH_SEARCH_STEPS = 50;
    // How much of the residual (its F statistic, 1 for pure noise) the backlash has to explain to be used
    constexpr double BACKLASH_MIN_F = 6.;
    // 1 - correlation^2 of pulses and time below which they cannot be told apart
    constexpr double MIN_INDEPENDENCE = 1e-6;
    // The most the drift may move the star over the West leg, as a part of what the pulses moved it
    constexpr double MAX_DRIFT_SHARE = 0.5;
    // px^2, far under any centroid noise. At a steady cadence a backlash of the whole East leg, with its movement all
    // drift, fits noiseless samples as exactly as the true solution: rounding must not choose between them.
    constexpr double ROUNDING_RESIDUAL = 1e-9;
    // The most of the East leg the backlash may take: the rest must show the pulses' movement
    constexpr double MAX_BACKLASH_SHARE = 0.5;

    struct Solution
    {
        RaFit fit;
        double residual = 0.; // sum of squares, px^2
    };

    // The pulse that reached the axis for each sample when a reversal loses backlashMs: the axis follows the
    // commanded position pushing West, and backlashMs behind it pushing East
    std::vector<double> AxisPulses(const std::vector<RaSample>& samples, double backlashMs, bool startsEngagedEast)
    {
        std::vector<double> pulses;
        pulses.reserve(samples.size());
        double axis = samples.front().pulseMs + (startsEngagedEast ? backlashMs : 0.);
        for (const RaSample& s : samples)
        {
            axis = std::clamp(axis, s.pulseMs, s.pulseMs + backlashMs);
            pulses.push_back(axis);
        }
        return pulses;
    }

    struct Means
    {
        double pulse = 0., time = 0., x = 0., y = 0.;
    };

    Means MeansOf(const std::vector<RaSample>& samples, const std::vector<double>& pulses)
    {
        Means m;
        const double n = (double) samples.size();
        for (size_t i = 0; i < samples.size(); i++)
        {
            m.pulse += pulses[i] / n;
            m.time += (samples[i].timeMs - samples.front().timeMs) / n;
            m.x += samples[i].x / n;
            m.y += samples[i].y / n;
        }
        m.time += samples.front().timeMs; // from the first one, so a clock that stands still has no spread at all
        return m;
    }

    // The linear least squares for a given backlash
    std::optional<Solution> Solve(const std::vector<RaSample>& samples, double backlashMs, bool startsEngagedEast)
    {
        const std::vector<double> pulses = AxisPulses(samples, backlashMs, startsEngagedEast);
        const Means mean = MeansOf(samples, pulses);

        double pp = 0., pt = 0., tt = 0., px = 0., py = 0., tx = 0., ty = 0.;
        for (size_t i = 0; i < samples.size(); i++)
        {
            const double p = pulses[i] - mean.pulse;
            const double t = samples[i].timeMs - mean.time;
            const double x = samples[i].x - mean.x;
            const double y = samples[i].y - mean.y;
            pp += p * p;
            pt += p * t;
            tt += t * t;
            px += p * x;
            py += p * y;
            tx += t * x;
            ty += t * y;
        }

        const double det = pp * tt - pt * pt;
        if (!(det > MIN_INDEPENDENCE * pp * tt))
            return std::nullopt;

        Solution s;
        s.fit.pulseX = (px * tt - tx * pt) / det;
        s.fit.pulseY = (py * tt - ty * pt) / det;
        s.fit.driftX = (tx * pp - px * pt) / det;
        s.fit.driftY = (ty * pp - py * pt) / det;
        s.fit.backlashMs = backlashMs;
        for (size_t i = 0; i < samples.size(); i++)
        {
            const double p = pulses[i] - mean.pulse;
            const double t = samples[i].timeMs - mean.time;
            const double ex = samples[i].x - mean.x - s.fit.pulseX * p - s.fit.driftX * t;
            const double ey = samples[i].y - mean.y - s.fit.pulseY * p - s.fit.driftY * t;
            s.residual += ex * ex + ey * ey;
        }
        return s;
    }

    // The solution with the smallest residual, for a backlash of 0 to maxMs: a coarse pass, then one around its best
    Solution SearchBacklash(const std::vector<RaSample>& samples, const Solution& none, double maxMs, bool startsEngagedEast)
    {
        Solution best = none;
        double lo = 0.;
        double hi = maxMs;
        for (int pass = 0; pass < 2; pass++)
        {
            const double step = (hi - lo) / BACKLASH_SEARCH_STEPS;
            for (int i = 0; i <= BACKLASH_SEARCH_STEPS; i++)
            {
                std::optional<Solution> s = Solve(samples, lo + i * step, startsEngagedEast);
                if (s && s->residual < best.residual)
                    best = *s;
            }
            lo = std::max(0., best.fit.backlashMs - step);
            hi = std::min(maxMs, best.fit.backlashMs + step);
        }
        return best;
    }
} // namespace

std::optional<RaFit> FitRaLegs(const std::vector<RaSample>& samples, bool startsEngagedEast)
{
    if (samples.empty())
        return std::nullopt;
    const auto westEnd = std::max_element(samples.begin(), samples.end(),
                                          [](const RaSample& a, const RaSample& b) { return a.pulseMs < b.pulseMs; });
    if (samples.end() - westEnd <= MIN_EAST_SAMPLES)
        return std::nullopt;

    const std::optional<Solution> none = Solve(samples, 0., startsEngagedEast);
    if (!none)
        return std::nullopt;

    const double eastMs = westEnd->pulseMs - samples.back().pulseMs;
    const Solution withBacklash = SearchBacklash(samples, *none, eastMs, startsEngagedEast);

    // two coordinates a sample, less the start, pulse and drift vectors and the backlash
    const double freedom = 2. * (double) samples.size() - 7.;
    const double gain = none->residual - withBacklash.residual;
    const bool clear = gain > ROUNDING_RESIDUAL && gain * freedom > BACKLASH_MIN_F * withBacklash.residual;
    if (clear && withBacklash.fit.backlashMs > MAX_BACKLASH_SHARE * eastMs)
        return std::nullopt;
    const RaFit& fit = clear ? withBacklash.fit : none->fit;

    const double drifted = std::hypot(fit.driftX, fit.driftY) * (westEnd->timeMs - samples.front().timeMs);
    const double pulsed = std::hypot(fit.pulseX, fit.pulseY) * (westEnd->pulseMs - samples.front().pulseMs);
    if (!(drifted <= MAX_DRIFT_SHARE * pulsed))
        return std::nullopt;
    return fit;
}

} // namespace calibration_fit
