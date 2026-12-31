// Direct tests of calibration_fit::FitRaLegs (#349): positions made from a
// known pulse rate, drift and backlash must give them back.

#include <gtest/gtest.h>

#include "calibration_fit.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

using namespace calibration_fit;

namespace
{

constexpr double PULSE_X = 0.0030; // px per ms of West pulse
constexpr double PULSE_Y = -0.0020;

struct Truth
{
    double driftX = 0.; // px/ms
    double driftY = 0.;
    double backlashMs = 0.;
};

// The two legs one frame at a time: the true axis position follows from the backlash, the star from it and the clock
class Legs
{
public:
    explicit Legs(const Truth& truth) : m_truth(truth) { Measure(2000.); }

    Legs& Send(int count, double signedMs, double frameMs = 2000.)
    {
        for (int i = 0; i < count; i++)
        {
            const bool west = signedMs > 0.;
            if (west != m_west)
            {
                m_west = west;
                m_slackMs = m_truth.backlashMs;
            }
            const double taken = std::min(std::fabs(signedMs), m_slackMs);
            m_slackMs -= taken;
            m_axisMs += (west ? 1. : -1.) * (std::fabs(signedMs) - taken);
            m_sentMs += signedMs;
            Measure(std::fabs(signedMs) + frameMs);
        }
        return *this;
    }

    // Forgets the samples so far, the gears and the clock as they are
    Legs& StartAgain()
    {
        samples.clear();
        Measure(2000.);
        return *this;
    }

    std::vector<RaSample> samples;

private:
    void Measure(double passedMs)
    {
        m_timeMs += passedMs;
        samples.push_back({ m_sentMs, m_timeMs, 500. + PULSE_X * m_axisMs + m_truth.driftX * m_timeMs,
                            400. + PULSE_Y * m_axisMs + m_truth.driftY * m_timeMs });
    }

    Truth m_truth;
    double m_sentMs = 0.;
    double m_axisMs = 0.;
    double m_timeMs = 1e9;
    double m_slackMs = 0.;
    bool m_west = true;
};

// tolerance: a part of the pulse rate; the backlash search has a resolution, so a fit with backlash is not exact
void ExpectTruth(const std::optional<RaFit>& fit, const Truth& truth, double tolerance = 1e-6)
{
    ASSERT_TRUE(fit);
    const double rate = std::hypot(PULSE_X, PULSE_Y);
    EXPECT_NEAR(fit->pulseX, PULSE_X, tolerance * rate);
    EXPECT_NEAR(fit->pulseY, PULSE_Y, tolerance * rate);
    EXPECT_NEAR(fit->driftX, truth.driftX, tolerance * rate);
    EXPECT_NEAR(fit->driftY, truth.driftY, tolerance * rate);
}

} // namespace

TEST(CalibrationFit, SeparatesDriftFromPulses)
{
    const Truth truths[] = { { 0., 0., 0. }, { 5e-5, 0., 0. }, { -3e-5, 8e-5, 0. } };
    for (const Truth& t : truths)
    {
        Legs legs(t);
        legs.Send(12, 550.).Send(4, -1650.);
        std::optional<RaFit> fit = FitRaLegs(legs.samples, false);
        ExpectTruth(fit, t);
        EXPECT_EQ(fit->backlashMs, 0.);
    }
}

TEST(CalibrationFit, UnevenFramesAreOnlyTime)
{
    const Truth t { 4e-5, -6e-5, 0. };
    Legs legs(t);
    legs.Send(3, 550.).Send(1, 550., 30000.).Send(8, 550., 4000.).Send(2, -1650., 9000.).Send(2, -1650.);
    ExpectTruth(FitRaLegs(legs.samples, false), t);
}

TEST(CalibrationFit, BacklashAtTheReversalIsNotDriftOrRate)
{
    for (double backlash : { 100., 400., 1000., 2500. })
        for (int eastPulses : { 3, 4, 12 })
        {
            const Truth t { 4e-5, -6e-5, backlash };
            Legs legs(t);
            legs.Send(12, 550.).Send(eastPulses, -6600. / eastPulses);
            SCOPED_TRACE(std::to_string(backlash) + " ms, " + std::to_string(eastPulses) + " East pulses");
            std::optional<RaFit> fit = FitRaLegs(legs.samples, false);
            ExpectTruth(fit, t, 1e-3);
            EXPECT_NEAR(fit->backlashMs, backlash, 5.);
        }
}

TEST(CalibrationFit, AWestLegAfterAnEastOneStartsWithTheBacklash)
{
    const Truth t { 4e-5, -6e-5, 800. };
    Legs legs(t);
    legs.Send(5, 550.).Send(5, -550.).StartAgain().Send(12, 550.).Send(4, -1650.);
    ExpectTruth(FitRaLegs(legs.samples, true), t, 1e-3);
}

TEST(CalibrationFit, RefusesSamplesThatCannotTell)
{
    const Truth t { 4e-5, 0., 0. };
    EXPECT_FALSE(FitRaLegs({}, false));

    Legs west(t);
    west.Send(12, 550.);
    EXPECT_FALSE(FitRaLegs(west.samples, false)) << "no East leg";

    Legs shortEast(t);
    shortEast.Send(12, 550.).Send(2, -3300.);
    EXPECT_FALSE(FitRaLegs(shortEast.samples, false)) << "two East pulses";

    Legs stopped(t);
    stopped.Send(12, 550.).Send(4, -1650.);
    for (RaSample& s : stopped.samples)
        s.timeMs = 5.;
    EXPECT_FALSE(FitRaLegs(stopped.samples, false)) << "a clock that stands still";
}

TEST(CalibrationFit, RefusesAnEastLegThatDidNotMoveTheStar)
{
    // it looks like a drift as fast as the pulses
    for (int eastPulses : { 4, 12 })
    {
        Legs dead({ 0., 0., 1e9 });
        dead.Send(12, 550.).Send(eastPulses, -6600. / eastPulses);
        EXPECT_FALSE(FitRaLegs(dead.samples, false)) << eastPulses;
    }
}
