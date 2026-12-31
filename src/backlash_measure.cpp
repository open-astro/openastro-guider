/*
 *  backlash_measure.cpp
 *  PHD Guiding
 *
 *  See backlash_measure.h.
 */

#include "backlash_measure.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace backlash_measure
{

static const double MIN_LEG_MS = 8000.;
static const double MEASURABLE_BACKLASH_MS = 4000.;
static const double PASS_FRACTION = 0.9; // of a North step, for a South step to count as good
static const double MAX_SIGMA_STEPS = 0.5; // the worst uncertainty of a usable result, in steps
// The least the distances of two pulses are taken to differ by, as a fraction of a step. A dozen steps cannot show that
// a mount is more even than this, or that it moves South exactly as fast as North.
static const double MIN_MOTION_SCATTER = 0.03;
// How much faster or slower South may be than North, as a fraction, before the trial counts as missed. It adds up over
// every South pulse, so with the steps of a leg it is far more than the backlash's own uncertainty.
static const double MAX_SOUTH_RATE_DIFFERENCE = 0.05;
// How much shorter than the usual South step one is at least, as a fraction of a North step, before the mount counts as
// stuck in it. The scatter alone is not enough: from the few North steps of a short leg it can come out far too small.
// A shorter stall is not told from an uneven step, and still lowers the result.
static const double MIN_STALL_FRACTION = 0.15;
static const double MAX_NEGATIVE_MS = 200.;
static const double MAX_SIGMAS = 3.;

int LegStepCount(int pulseMs, double clearedMs)
{
    double steps = std::max(std::ceil(MIN_LEG_MS / pulseMs), 1.5 * clearedMs / pulseMs);
    return static_cast<int>(std::max(steps, std::ceil(MEASURABLE_BACKLASH_MS / pulseMs) + STEADY_SOUTH_STEPS));
}

// What makes the North steps differ, as variances in px^2
struct StepScatter
{
    double position; // of one measured star position
    double motion; // of the distance one pulse moves the mount
};

// An error of one position makes one step longer and the next one shorter, so it shows as a negative correlation between
// neighbours; uneven motion does not. The two add up very differently over a leg.
static StepScatter ScatterOf(const std::vector<double>& positions, double meanStep)
{
    size_t steps = positions.size() - 1;
    double sumSq = 0.;
    double sumLag = 0.;
    double prev = 0.;
    for (size_t i = 1; i <= steps; i++)
    {
        double dev = positions[i] - positions[i - 1] - meanStep;
        sumSq += dev * dev;
        sumLag += dev * prev;
        prev = dev;
    }
    double total = sumSq / (steps - 1); // of the step lengths
    StepScatter s;
    // taking off the mean makes even independent steps look correlated by -total / steps
    double correlated = -sumLag / (steps - 1) - total / steps;
    s.position = std::min(std::max(correlated, 0.), total / 2.);
    s.motion = std::max(total - 2. * s.position, std::pow(MIN_MOTION_SCATTER * meanStep, 2));
    return s;
}

// The number of South steps at which the mount has made STEADY_SOUTH_STEPS good ones in a row, 0 if it never does
static size_t SteadyAt(const std::vector<double>& south, double northStep, double driftPerStep)
{
    int good = 0;
    double prev = 0.;
    for (size_t i = 1; i < south.size(); i++)
    {
        double travel = south[i - 1] - south[i] + driftPerStep;
        // the average with the step before allows for mounts that move short-long-short-long
        bool isGood = travel > 0. && std::max(travel, (travel + prev) / 2.) >= PASS_FRACTION * northStep;
        good = isGood ? good + 1 : 0;
        if (good == STEADY_SOUTH_STEPS)
            return i;
        prev = travel;
    }
    return 0;
}

// The position up to which South's rate is read, from the one at `from` on: the end of the leg, or the last one before a
// step clearly shorter than the others, where the mount stuck again. One such step would make the whole rate too low.
static size_t RateEnd(const std::vector<double>& south, size_t from, size_t steadyAt, double northStep,
                      const StepScatter& scatter)
{
    std::vector<double> sorted;
    for (size_t i = from + 1; i < south.size(); i++)
        sorted.push_back(south[i - 1] - south[i]);
    std::sort(sorted.begin(), sorted.end());
    double usual = sorted[(sorted.size() - 1) / 2]; // the lower one of two, for mounts that move short-long-short-long
    double sigma = std::sqrt(scatter.motion + 2. * scatter.position);
    double shortest = usual - std::max(MAX_SIGMAS * sigma, MIN_STALL_FRACTION * northStep);
    for (size_t i = steadyAt + 1; i < south.size(); i++)
        if (south[i - 1] - south[i] < shortest)
            return i - 1;
    return south.size() - 1;
}

Measurement Measure(const std::vector<double>& north, const std::vector<double>& south, int pulseMs, double northDriftPx)
{
    Measurement m;
    if (north.size() < 4 || pulseMs <= 0)
        return m;

    double northSteps = static_cast<double>(north.size() - 1);
    double rawStep = (north.back() - north.front()) / northSteps;
    double driftPerStep = northDriftPx / northSteps;
    double northStep = rawStep - driftPerStep;
    if (northStep <= 0.)
    {
        m.result = Result::Erratic;
        return m;
    }
    m.northRate = northStep / pulseMs;
    m.northStep = northStep;
    m.driftPerStep = driftPerStep;

    size_t steps = SteadyAt(south, northStep, driftPerStep);
    if (steps == 0)
    {
        m.result = Result::TooFewSouth;
        return m;
    }

    m.steadyAt = steps;

    // The backlash is the pulse time that moved nothing. The travel is turned into pulses with South's own step, from
    // the steady steps to the end of the leg, or to where it sticks again: a mount that moves less per pulse South than
    // North has no backlash for it. The first steady step is left out, as the backlash may have taken the start of it.
    double travel = south.front() - south[steps] + steps * driftPerStep;
    constexpr int WHOLE_STEPS = STEADY_SOUTH_STEPS - 1; // up to the position the backlash is read at
    const size_t rateFrom = steps - WHOLE_STEPS;
    const StepScatter scatter = ScatterOf(north, rawStep);
    const size_t rateEnd = RateEnd(south, rateFrom, steps, northStep, scatter);
    double rateSteps = static_cast<double>(rateEnd - rateFrom);
    double southStep = (south[rateFrom] - south[rateEnd]) / rateSteps + driftPerStep;
    if (southStep <= 0.) // it went back after the steady steps
    {
        m.result = Result::Erratic;
        return m;
    }
    double moved = travel / southStep; // in pulses
    m.px = (steps - moved) * northStep;

    // In time, it is steps * pulse - travel / South's rate, and up to four positions have an error in it: the one the
    // South leg begins at, the one the backlash is read at, and the two that give South's step, the last of which may
    // be the one it is read at. Uneven motion adds up over the South steps that moved the star, and in the rate.
    double share = moved / rateSteps;
    double readAt = steps == rateEnd ? (1. - share) * (1. - share) : 1. + share * share;
    double variance = scatter.position * (1. + share * share + readAt) +
        scatter.motion *
            (std::max(moved - WHOLE_STEPS, 0.) + WHOLE_STEPS * (1. - share) * (1. - share) +
             (rateSteps - WHOLE_STEPS) * share * share);
    m.sigmaPx = std::sqrt(variance);
    m.sigmaMs = m.sigmaPx / m.northRate;

    // The trial makes up for the South pulses the backlash took, so a whole leg of them moves the star each way. Where
    // it ends has the unevenness of them all in it, two measured positions and the error of the trial pulse.
    double southSteps = static_cast<double>(south.size() - 1);
    double endVariance = variance + scatter.motion * (northSteps + southSteps) + 2. * scatter.position;
    m.trialMarginPx = MAX_SOUTH_RATE_DIFFERENCE * southSteps * northStep + MAX_SIGMAS * std::sqrt(endVariance);

    // it went clearly further South than the same pulses took it North
    bool negative = (steps * northStep - travel) / m.northRate < -std::max(MAX_NEGATIVE_MS, MAX_SIGMAS * m.sigmaMs);
    if (negative || m.sigmaPx > MAX_SIGMA_STEPS * northStep)
        m.result = Result::Erratic;
    else if (m.px >= 0.7 * northSteps * northStep)
        m.result = Result::TooFewNorth;
    else
        m.result = Result::Valid;

    m.px = std::max(m.px, 0.);
    m.ms = static_cast<int>(m.px / m.northRate);
    return m;
}

// Whether the star fell more than a step behind within two moves in a row, the trial pulse being the last one. A small
// difference in rate adds up slowly over the leg; a mount that sticks loses it at once.
static bool StuckAgain(const Measurement& m, const std::vector<double>& south, double trialEnd)
{
    double lagBefore = 0.;
    for (size_t i = m.steadyAt + 1; i <= south.size(); i++)
    {
        const bool trial = i == south.size();
        double travel = south[i - 1] - (trial ? trialEnd : south[i]) + m.driftPerStep;
        double lag = (trial ? m.px : m.northStep) - travel;
        if (lagBefore + lag > m.northStep)
            return true;
        lagBefore = lag;
    }
    return false;
}

bool TrialMissed(const Measurement& m, const std::vector<double>& south, double trialEnd, double missPx, double tolerancePx)
{
    double miss = std::fabs(missPx);
    return miss > tolerancePx && (miss > m.trialMarginPx || StuckAgain(m, south, trialEnd));
}

} // namespace backlash_measure
