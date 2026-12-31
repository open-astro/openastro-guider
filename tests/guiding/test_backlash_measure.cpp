// The arithmetic of the Dec backlash measurement (open-astro/openastro-guider#350).
//
// Until #350 the measured backlash was low by 10 % of all South pulses it was read from (75 ms for a true 300 ms),
// it was read as soon as two South steps looked good, the trial pulse that checks it was only logged, and its
// uncertainty was 2 to 4 times too small. Here a simulated mount with a known backlash makes the pulses that
// BacklashTool sends, its trial pulse included.

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

#include "backlash_measure.h"

using namespace backlash_measure;

namespace
{

constexpr double kRate = 0.00194; // px/ms: 0.5x sidereal at the 3.87"/px of the night in #350
constexpr double kTolerancePx = 2.0 / 3.87; // BacklashTool::TRIAL_TOLERANCE_AS
constexpr double kClearedMs = 3 * 2577; // three clearing pulses of 5 px

struct Scenario
{
    double backlashMs = 0.;
    int pulseMs = 750;
    double driftPx = 0.; // per frame
    double noisePx = 0.; // standard deviation of a measured position
    double uneven = 0.; // standard deviation of a pulse's distance, as a fraction of it
    double southRate = 1.; // relative to North
    double southAlternates = 0.; // South pulses move this fraction more and less in turn, negative: less first
    int stallAfter = -1; // the mount sticks again after this many South pulses that moved it fully...
    double stallMs = 0.; // ...for this much pulse time
};

struct Outcome
{
    Measurement m;
    double missPx; // the trial pulse's, without the drift
    bool reliable; // what a client sees as "valid"
};

class SimMount
{
    const Scenario& m_s;
    std::mt19937 m_rng;
    std::normal_distribution<double> m_gauss;
    double m_pos = 0.;
    double m_slackMs;
    int m_fullSouthPulses = 0;
    int m_southPulses = 0;

    double Frame() { return m_pos + m_s.noisePx * m_gauss(m_rng); }

public:
    SimMount(const Scenario& s, unsigned int seed) : m_s(s), m_rng(seed), m_slackMs(s.backlashMs) { }

    double North(double ms)
    {
        m_pos += ms * kRate * (1. + m_s.uneven * m_gauss(m_rng)) + m_s.driftPx;
        return Frame();
    }

    double South(double ms)
    {
        double taken = std::min(ms, m_slackMs);
        m_slackMs -= taken;
        double turn = 1. + (m_southPulses++ % 2 ? -1. : 1.) * m_s.southAlternates;
        m_pos -= (ms - taken) * kRate * m_s.southRate * turn * (1. + m_s.uneven * m_gauss(m_rng)) - m_s.driftPx;
        if (taken == 0. && ++m_fullSouthPulses == m_s.stallAfter)
            m_slackMs = m_s.stallMs;
        return Frame();
    }

    Outcome Measure()
    {
        int steps = LegStepCount(m_s.pulseMs, kClearedMs);
        std::vector<double> north { Frame() };
        for (int i = 0; i < steps; i++)
            north.push_back(North(m_s.pulseMs));
        std::vector<double> south { north.back() };
        for (int i = 0; i < steps; i++)
            south.push_back(South(m_s.pulseMs));

        Outcome r;
        r.m = backlash_measure::Measure(north, south, m_s.pulseMs, m_s.driftPx * steps);
        double end = South(r.m.ms);
        r.missPx = end - north.front() - m_s.driftPx * (2 * steps + 1);
        r.reliable = r.m.result == Result::Valid && !TrialMissed(r.m, south, end, r.missPx, kTolerancePx);
        return r;
    }
};

Outcome MeasureOn(const Scenario& s, unsigned int seed = 1)
{
    return SimMount(s, seed).Measure();
}

// How the reported values compare with the truth over many nights
struct Statistics
{
    int runs = 0;
    int reliable = 0;
    int within1 = 0; // of the reliable ones, within one reported standard deviation of the truth
    int within2 = 0;
    int above3 = 0; // more than three above it

    double Of(int count) const { return static_cast<double>(count) / reliable; }
};

Statistics Repeat(const Scenario& s, int runs)
{
    Statistics st;
    st.runs = runs;
    for (int seed = 0; seed < runs; seed++)
    {
        Outcome r = MeasureOn(s, seed);
        if (!r.reliable)
            continue;
        st.reliable++;
        double sigmas = (r.m.ms - s.backlashMs) / r.m.sigmaMs;
        st.within1 += std::fabs(sigmas) <= 1.;
        st.within2 += std::fabs(sigmas) <= 2.;
        st.above3 += sigmas > 3.;
    }
    return st;
}

const double kBacklashes[] = { 0., 100., 300., 600., 1200., 2000., 3000., 4000. };
const int kPulses[] = { 500, 750, 1000, 1200 };
const double kDrifts[] = { -0.1, 0., 0.1 };

} // namespace

TEST(BacklashMeasure, ReadsTheTrueBacklash)
{
    // the issue's four cases read 75, 374, 899 and 1624 ms
    for (double backlash : { 300., 600., 1200., 2000. })
    {
        Scenario s;
        s.backlashMs = backlash;
        EXPECT_NEAR(MeasureOn(s).m.ms, backlash, 1.);
    }
}

TEST(BacklashMeasure, ExactWithoutNoiseWhateverThePulseAndTheDrift)
{
    for (double backlash : kBacklashes)
        for (int pulse : kPulses)
            for (double drift : kDrifts)
            {
                Scenario s;
                s.backlashMs = backlash;
                s.pulseMs = pulse;
                s.driftPx = drift;
                Outcome r = MeasureOn(s);
                SCOPED_TRACE(testing::Message() << backlash << " ms, pulse " << pulse << ", drift " << drift);
                EXPECT_TRUE(r.reliable);
                EXPECT_NEAR(r.m.ms, backlash, 1.);
                EXPECT_NEAR(r.m.px, backlash * kRate, 1e-6);
                EXPECT_NEAR(r.m.northRate, kRate, 1e-9);
                EXPECT_NEAR(r.missPx, 0., 0.01);
            }
}

// "Clearly above" is more than three of the reported standard deviations: a user or a client that allows for the
// stated uncertainty would still compensate too much. With the scatter read off 9 to 23 North steps the reported value
// is itself uncertain, so it is not the 0.13 % of a perfectly known one: under 0.3 % over all the cases, and in any one of
// them no more than 1.5 %.
TEST(BacklashMeasure, NotClearlyAboveTheTruthAndHonestAboutItsError)
{
    int reliable = 0;
    int above3 = 0;
    for (double backlash : kBacklashes)
        for (int pulse : kPulses)
            for (double drift : kDrifts)
                for (double noise : { 0.05, 0.1, 0.2 })
                    for (double uneven : { 0., 0.05 })
                    {
                        Scenario s;
                        s.backlashMs = backlash;
                        s.pulseMs = pulse;
                        s.driftPx = drift;
                        s.noisePx = noise;
                        s.uneven = uneven;
                        Statistics st = Repeat(s, 1000);
                        SCOPED_TRACE(testing::Message() << backlash << " ms, pulse " << pulse << ", drift " << drift
                                                        << ", noise " << noise << ", uneven " << uneven);
                        // nominally 68 % and 95 %. Higher where the 3 % floor on the unevenness decides
                        EXPECT_GE(st.Of(st.within1), 0.62);
                        EXPECT_GE(st.Of(st.within2), 0.91);
                        EXPECT_LE(st.Of(st.above3), 0.015);
                        reliable += st.reliable;
                        above3 += st.above3;
                        // a steady mount is not turned away (0.2 px of noise is a fifth of the shortest step)
                        if (uneven == 0.)
                        {
                            EXPECT_GE(st.reliable, 0.8 * st.runs);
                        }
                    }
    EXPECT_LE(above3, 0.003 * reliable) << above3 << " of " << reliable;
}

TEST(BacklashMeasure, UncertaintyIsNotJustLarge)
{
    // an evenly moving mount with noise well above the floor: the stated spread is no less than the real one, and at
    // most half as large again (some of the noise passes for unevenness, which counts for more)
    Scenario s;
    s.backlashMs = 1200.;
    s.pulseMs = 500;
    s.noisePx = 0.15;
    double sumSq = 0.;
    double sumSigma = 0.;
    const int runs = 2000;
    for (int seed = 0; seed < runs; seed++)
    {
        Outcome r = MeasureOn(s, seed);
        sumSq += std::pow(r.m.ms - s.backlashMs, 2);
        sumSigma += r.m.sigmaMs;
    }
    double ratio = sumSigma / runs / std::sqrt(sumSq / runs);
    EXPECT_GT(ratio, 1.0);
    EXPECT_LT(ratio, 1.6);
}

TEST(BacklashMeasure, StallAfterTwoGoodStepsIsCounted)
{
    Scenario s;
    s.backlashMs = 600.;
    s.stallAfter = 2; // where the measurement used to stop
    s.stallMs = 900.;
    Outcome r = MeasureOn(s);
    EXPECT_NEAR(r.m.ms, 1500., 1.); // all the pulse time that moved nothing
    EXPECT_TRUE(r.reliable);
}

// A later stall shorter than a step does not fail the trial, so it must not get into South's rate: that read 313 ms
TEST(BacklashMeasure, ALaterShortStallDoesNotLowerTheResult)
{
    for (int pulse : { 750, 1000 })
        for (double stall : { 500., 700. })
            for (int stallAfter : { 3, 5, 6 })
                for (double noise : { 0., 0.1 })
                {
                    Scenario s;
                    s.backlashMs = 600.;
                    s.pulseMs = pulse;
                    s.noisePx = noise;
                    s.stallAfter = stallAfter;
                    s.stallMs = stall;
                    double sum = 0.;
                    int reliable = 0;
                    int below3 = 0;
                    for (int seed = 0; seed < 1000; seed++)
                    {
                        Outcome r = MeasureOn(s, seed);
                        if (!r.reliable)
                            continue;
                        reliable++;
                        sum += r.m.ms;
                        below3 += r.m.ms < s.backlashMs - 3. * r.m.sigmaMs;
                    }
                    SCOPED_TRACE(testing::Message() << "pulse " << pulse << ", stall " << stall << " ms after " << stallAfter
                                                    << ", noise " << noise << ", reliable " << reliable);
                    ASSERT_GT(reliable, 0);
                    EXPECT_GT(sum / reliable, s.backlashMs - 40.);
                    EXPECT_LE(below3, 0.015 * reliable);
                }
}

// With long pulses a leg has few steps, and one that is a fifth too short takes hundreds of ms off the result
TEST(BacklashMeasure, ALaterShortStallDoesNotLowerTheResultOfLongPulses)
{
    struct Case
    {
        int pulseMs;
        double stallMs;
    };
    for (const Case& c : { Case { 1200, 290. }, Case { 2500, 500. }, Case { 2500, 600. } })
    {
        Scenario s;
        s.backlashMs = 600.;
        s.pulseMs = c.pulseMs;
        s.stallAfter = 3;
        s.stallMs = c.stallMs;
        Outcome r = MeasureOn(s);
        EXPECT_TRUE(r.reliable);
        EXPECT_NEAR(r.m.ms, 600., 1.) << "pulse " << c.pulseMs << ", stall " << c.stallMs;
    }
}

// South alone moves short-long-short-long: a short step is no stall
TEST(BacklashMeasure, AlternatingSouthStepsAreNotStalls)
{
    for (double backlash : { 0., 1200. })
    {
        Scenario s;
        s.backlashMs = backlash;
        s.noisePx = 0.05;
        s.southAlternates = -0.15;
        Statistics st = Repeat(s, 3000);
        EXPECT_GE(st.reliable, 0.8 * st.runs);
        EXPECT_LE(st.Of(st.above3), 0.025) << backlash;
    }
}

TEST(BacklashMeasure, LaterStallFailsTheTrial)
{
    // the night in #350: 870 ms measured, then the mount stuck again and the trial ended 4.2 px short
    Scenario s;
    s.backlashMs = 870.;
    s.noisePx = 0.1;
    s.stallAfter = 5;
    s.stallMs = 2160.;
    int failed = 0;
    for (unsigned int seed = 0; seed < 200; seed++)
    {
        Outcome r = MeasureOn(s, seed);
        // unless noise kept it measuring until the second stall was over: then that is in the result, rightly
        bool bothStalls = std::fabs(r.m.ms - (870. + 2160.)) < 3. * r.m.sigmaMs;
        EXPECT_TRUE(!r.reliable || bothStalls) << "seed " << seed << ", " << r.m.ms << " ms, miss " << r.missPx;
        failed += !r.reliable;
    }
    EXPECT_GE(failed, 190);
}

TEST(BacklashMeasure, AStallAtTheEndOfTheLegFailsTheTrial)
{
    // The last South pulses and the trial pulse: over a long leg the total miss alone is within what a slightly slower
    // South adds up to
    // after 13 only the trial pulse sticks
    for (int stallAfter : { 9, 12, 13 })
    {
        Scenario s;
        s.backlashMs = 1000.;
        s.noisePx = 0.15;
        s.stallAfter = stallAfter;
        s.stallMs = 2000.;
        int failed = 0;
        for (unsigned int seed = 0; seed < 500; seed++)
        {
            Outcome r = MeasureOn(s, seed);
            failed += !r.reliable;
        }
        EXPECT_GE(failed, 460) << stallAfter;
    }
}

TEST(BacklashMeasure, StallOfABacklashFreeMountFailsTheTrialToo)
{
    // nothing measured, so no trial pulse is sent, but the star is still not back where it began
    Scenario s;
    s.stallAfter = 5;
    s.stallMs = 1500.;
    Outcome r = MeasureOn(s);
    EXPECT_EQ(r.m.ms, 0);
    EXPECT_FALSE(r.reliable);
}

TEST(BacklashMeasure, ErraticMountGivesNoResult)
{
    for (double uneven : { 0.4, 0.8 })
    {
        Scenario s;
        s.backlashMs = 800.;
        s.uneven = uneven;
        int reliable = 0;
        int erratic = 0;
        for (unsigned int seed = 0; seed < 1000; seed++)
        {
            Outcome r = MeasureOn(s, seed);
            reliable += r.reliable;
            erratic += r.m.result == Result::Erratic;
        }
        EXPECT_LE(reliable, 100) << uneven;
        EXPECT_GE(erratic, 500) << uneven;
    }
}

TEST(BacklashMeasure, FurtherSouthThanNorthIsErratic)
{
    // -200 ms: the check multiplied by the rate instead of dividing by it, and could not fire
    Scenario s;
    s.southRate = 1.2; // 3 steps * 750 ms * 20 % = 450 ms
    EXPECT_EQ(MeasureOn(s).m.result, Result::Erratic);
    s.southRate = 1.05; // 112 ms is taken as no backlash
    Measurement m = MeasureOn(s).m;
    EXPECT_EQ(m.result, Result::Valid);
    EXPECT_EQ(m.ms, 0);
}

// A pulse that moves less South than North is a difference in rate, not backlash
TEST(BacklashMeasure, ASlowerSouthIsNotBacklash)
{
    for (double southRate : { 0.92, 0.95, 0.97, 1.03 })
        for (int pulse : { 500, 1000, 1500 })
            for (double backlash : { 0., 300., 600., 1000. })
            {
                Scenario s;
                s.southRate = southRate;
                s.pulseMs = pulse;
                s.backlashMs = backlash;
                Measurement m = MeasureOn(s).m;
                EXPECT_EQ(m.result, Result::Valid);
                EXPECT_NEAR(m.ms, backlash, 1.) << "south " << southRate << ", pulse " << pulse;
            }

    // With noise: the average stays near the truth, and hardly any result is clearly above it
    for (double backlash : { 0., 600. })
    {
        Scenario s;
        s.southRate = 0.95;
        s.pulseMs = 1000;
        s.noisePx = 0.1;
        s.backlashMs = backlash;
        double sum = 0.;
        int above3 = 0;
        const int runs = 1000;
        for (int seed = 0; seed < runs; seed++)
        {
            Measurement m = MeasureOn(s, seed).m;
            sum += m.ms;
            above3 += m.ms > backlash + 3. * m.sigmaMs;
        }
        EXPECT_LT(sum / runs, backlash + 70.);
        EXPECT_LE(above3, 15);
    }
}

TEST(BacklashMeasure, ShortLongStepsAreSmoothed)
{
    std::vector<double> north { 0., 1., 2., 3., 4., 5., 6., 7., 8. };
    // 1 step of backlash, then 0.8 and 1.2 px in turn
    std::vector<double> south { 8., 8., 6.8, 6.0, 4.8, 4.0, 2.8, 2.0, 0.8 };
    Measurement m = Measure(north, south, 500, 0.);
    EXPECT_EQ(m.result, Result::Valid);
    EXPECT_NEAR(m.ms, 400, 1.);
}

TEST(BacklashMeasure, NoSteadySouthSteps)
{
    std::vector<double> north { 0., 1., 2., 3., 4. };
    EXPECT_EQ(Measure(north, { 4., 4., 4., 4., 4. }, 500, 0.).result, Result::TooFewSouth);
    EXPECT_EQ(Measure(north, { 4., 4., 4., 3., 2. }, 500, 0.).result, Result::TooFewSouth); // two are not enough
    // drift to the South alone is not a South step
    EXPECT_EQ(Measure({ 0., .5, 1., 1.5, 2. }, { 2., 1.5, 1., .5, 0. }, 500, -2.).result, Result::TooFewSouth);
}

TEST(BacklashMeasure, UnusableNorthLeg)
{
    Measurement m = Measure({ 0., 1., 2. }, { 2., 1., 0. }, 500, 0.);
    EXPECT_EQ(m.result, Result::TooFewNorth);
    EXPECT_EQ(m.ms, 0);
    EXPECT_EQ(m.northRate, 0.);
    EXPECT_EQ(Measure({}, {}, 500, 0.).result, Result::TooFewNorth);
    EXPECT_EQ(Measure({ 4., 3., 2., 1., 0. }, { 0., 1., 2., 3., 4. }, 500, 0.).result, Result::Erratic);
    EXPECT_EQ(Measure({ 1., 1., 1., 1. }, { 1., 1., 1., 1. }, 500, 0.).result, Result::Erratic);
}

TEST(BacklashMeasure, BacklashOfMostOfTheNorthLegIsALowerBound)
{
    // 16 steps, of which 12 are taken up
    std::vector<double> north;
    for (int i = 0; i <= 16; i++)
        north.push_back(i);
    std::vector<double> south(13, 16.);
    south.insert(south.end(), { 15., 14., 13. });
    Measurement m = Measure(north, south, 500, 0.);
    EXPECT_EQ(m.result, Result::TooFewNorth);
    EXPECT_EQ(m.ms, 6000);
}

TEST(BacklashMeasure, LegsHaveRoomForFourSecondsOfBacklash)
{
    EXPECT_EQ(LegStepCount(500, 0.), 16); // 8 s
    EXPECT_EQ(LegStepCount(1200, 0.), 7);
    EXPECT_EQ(LegStepCount(2500, 0.), 5); // 8 s alone is 4 steps, which leaves room for one stalled one
    EXPECT_EQ(LegStepCount(500, 10000.), 30); // half as much again as it took to clear

    for (int pulse = 200; pulse <= 5000; pulse += 50)
    {
        std::vector<double> north;
        int steps = LegStepCount(pulse, 0.);
        for (int i = 0; i <= steps; i++)
            north.push_back(i);
        std::vector<double> south;
        for (int i = 0; i <= steps; i++)
            south.push_back(steps - std::max(0., i - 4000. / pulse));
        Measurement m = Measure(north, south, pulse, 0.);
        EXPECT_NE(m.result, Result::TooFewSouth) << "pulse " << pulse;
        EXPECT_NEAR(m.ms, 4000, 1.) << "pulse " << pulse;
    }
}

TEST(BacklashMeasure, TrialMissedBeyondToleranceAndMargin)
{
    Measurement m;
    m.steadyAt = 1;
    m.northStep = 1.;
    m.px = 1.;
    m.trialMarginPx = 1.5;
    const std::vector<double> steady { 5., 4., 3., 2., 1. };
    EXPECT_FALSE(TrialMissed(m, steady, 0., 1.4, 0.5));
    EXPECT_FALSE(TrialMissed(m, steady, 0., -1.4, 0.5));
    EXPECT_TRUE(TrialMissed(m, steady, 0., 1.6, 0.5));
    EXPECT_TRUE(TrialMissed(m, steady, 0., -1.6, 0.5)); // over-shot
    EXPECT_FALSE(TrialMissed(m, steady, 0., 1.6, 1.7)); // under 2 arcsec
    // stuck again, in the leg and at the trial pulse
    EXPECT_TRUE(TrialMissed(m, { 5., 4., 3.9, 3.7, 2.7 }, 1.7, 1.4, 0.5));
    EXPECT_TRUE(TrialMissed(m, { 5., 4., 3., 2., 1.6 }, 1.4, 1.4, 0.5));
}

// A mount a little faster or slower South, or a little uneven, is measured as well as Measure can: the star is off at
// the end only because that added up over the legs, and the result is not turned away for it
TEST(BacklashMeasure, ASteadyMountPassesTheTrial)
{
    struct Case
    {
        double southRate, uneven;
    };
    for (const Case& c : { Case { 0.95, 0. }, Case { 0.97, 0. }, Case { 1.03, 0. }, Case { 1., 0.1 }, Case { 0.97, 0.05 } })
        for (double backlash : { 300., 600., 1000. })
            for (int pulse : { 500, 1000 })
            {
                Scenario s;
                s.backlashMs = backlash;
                s.pulseMs = pulse;
                s.noisePx = 0.1;
                s.southRate = c.southRate;
                s.uneven = c.uneven;
                int measured = 0;
                int confirmed = 0;
                for (unsigned int seed = 0; seed < 500; seed++)
                {
                    Outcome r = MeasureOn(s, seed);
                    measured += r.m.result == Result::Valid;
                    confirmed += r.reliable;
                }
                EXPECT_GE(measured, 450);
                EXPECT_GE(confirmed, 0.97 * measured)
                    << "south " << c.southRate << ", uneven " << c.uneven << ", " << backlash << " ms, pulse " << pulse;
            }
}
