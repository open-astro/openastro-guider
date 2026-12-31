// Unit tests for src/guiding_assistant_math.cpp — the Guiding Assistant's
// measurement statistics and recommendation logic, extracted from
// GuidingAsstWin so the dialog and the headless JSON-RPC controller share
// one implementation.
//
// Links the REAL production guiding_assistant_math.cpp and guiding_stats.cpp
// (both wx-free). Expected values are derived by hand from the formulas the
// dialog has always used (see the comments on each test).

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <random>
#include <vector>

#include "guiding_assistant_math.h"

using namespace ga_math;

namespace
{

// One sample every `cadence` seconds.
Sample MakeSample(int i, double cadence, double ra, double dec, double snr = 20.0, double mass = 1000.0)
{
    Sample s;
    s.ra = ra;
    s.dec = dec;
    s.time = i * cadence;
    s.snr = snr;
    s.mass = mass;
    return s;
}

// Deterministic "seeing": alternate +/- amplitude.
double Jitter(int i, double amplitude)
{
    return (i % 2 == 0) ? amplitude : -amplitude;
}

} // namespace

// ---------------------------------------------------------------------------
// Accumulator: the per-sample statistics the dialog's UpdateInfo() maintains
// ---------------------------------------------------------------------------

TEST(GuidingAssistantAccumulator, StartsEmpty)
{
    Accumulator acc;
    acc.Reset(2.0);
    EXPECT_EQ(acc.Count(), 0u);
    EXPECT_DOUBLE_EQ(acc.DecDriftPxPerMin(), 0.0);
    EXPECT_DOUBLE_EQ(acc.MaxRaRatePxPerSec(), 0.0);
    EXPECT_DOUBLE_EQ(acc.AvgSnr(), 0.0);
}

TEST(GuidingAssistantAccumulator, CountsSamplesAndAveragesSnrAndMass)
{
    Accumulator acc;
    acc.Reset(2.0);
    acc.AddSample(MakeSample(0, 2.0, 0, 0, 10.0, 100.0));
    acc.AddSample(MakeSample(1, 2.0, 0, 0, 20.0, 300.0));
    EXPECT_EQ(acc.Count(), 2u);
    EXPECT_DOUBLE_EQ(acc.AvgSnr(), 15.0);
    EXPECT_DOUBLE_EQ(acc.AvgMass(), 200.0);
}

TEST(GuidingAssistantAccumulator, LinearDecDriftIsRecoveredInPxPerMinute)
{
    // dec drifts 0.5 px/min = 1/120 px/s; the fit's slope is per second,
    // scaled by 60.
    Accumulator acc;
    acc.Reset(2.0);
    for (int i = 0; i < 60; i++)
        acc.AddSample(MakeSample(i, 2.0, 0.0, (i * 2.0) / 120.0));
    EXPECT_NEAR(acc.DecDriftPxPerMin(), 0.5, 1e-9);
}

TEST(GuidingAssistantAccumulator, DecDriftUsesTheExactSampleTimes)
{
    // Sub-second cadence from an arbitrary zero: whole-second times would put several samples on one time (#345)
    Accumulator acc;
    acc.Reset(0.5);
    for (int i = 0; i < 10; i++)
    {
        Sample s = MakeSample(i, 0.7, 0.0, i * 0.7 / 120.0);
        s.time += 86400.25;
        acc.AddSample(s);
    }
    EXPECT_NEAR(acc.DecDriftPxPerMin(), 0.5, 1e-9);
}

TEST(GuidingAssistantAccumulator, RaDriftIsNetDisplacementOverElapsedTime)
{
    // (last ra - first ra) / elapsed seconds * 60
    Accumulator acc;
    acc.Reset(2.0);
    for (int i = 0; i < 31; i++)
        acc.AddSample(MakeSample(i, 2.0, 0.05 * i, 0.0));
    // last ra = 1.5 px after 60 s -> 1.5 px/min
    EXPECT_NEAR(acc.RaDriftPxPerMin(60.0), 1.5, 1e-9);
    // elapsed of zero must not divide by zero
    EXPECT_DOUBLE_EQ(acc.RaDriftPxPerMin(0.0), 0.0);
}

TEST(GuidingAssistantAccumulator, HighFrequencyRmsIgnoresSlowDriftButSeesJitter)
{
    Accumulator drift;
    drift.Reset(2.0);
    Accumulator jitter;
    jitter.Reset(2.0);
    for (int i = 0; i < 100; i++)
    {
        drift.AddSample(MakeSample(i, 2.0, 0.01 * i, 0.01 * i));
        jitter.AddSample(MakeSample(i, 2.0, Jitter(i, 0.5), Jitter(i, 0.5)));
    }
    EXPECT_LT(drift.RaHighFreqRms(), 0.05);
    EXPECT_LT(drift.DecHighFreqRms(), 0.05);
    EXPECT_GT(jitter.RaHighFreqRms(), 0.2);
    EXPECT_GT(jitter.DecHighFreqRms(), 0.2);
    EXPECT_NEAR(jitter.TotalHighFreqRms(), std::hypot(jitter.RaHighFreqRms(), jitter.DecHighFreqRms()), 1e-12);
}

TEST(GuidingAssistantAccumulator, SeeingReadsItsTrueSizeAtEveryExposure)
{
    // #354: a true 1.00 px read 0.58, 0.42, 0.34 and 0.25 at 1, 2, 3 and 5 s, on top of a drift and a periodic error
    for (double cadence : { 0.5, 1.0, 2.0, 3.0, 5.0, 10.0 })
    {
        std::mt19937 rng(static_cast<unsigned int>(10 * cadence));
        std::normal_distribution<double> seeing(0.0, 1.0);
        double sumRa = 0.0, sumDec = 0.0;
        const int RUNS = 40;
        for (int run = 0; run < RUNS; run++)
        {
            Accumulator acc;
            acc.Reset(cadence);
            for (int i = 0; i * cadence <= 600.0; i++)
            {
                double const t = i * cadence;
                acc.AddSample(MakeSample(i, cadence, 0.01 * t + 5.0 * sin(2.0 * M_PI * t / 480.0) + seeing(rng),
                                         -0.05 * t + seeing(rng)));
            }
            sumRa += acc.RaHighFreqRms() / RUNS;
            sumDec += acc.DecHighFreqRms() / RUNS;
        }
        EXPECT_NEAR(sumRa, 1.0, 0.05) << cadence << " s";
        EXPECT_NEAR(sumDec, 1.0, 0.05) << cadence << " s";
    }
}

TEST(GuidingAssistantAccumulator, SeeingDoesNotSpanAGapAndTakesUnevenSamples)
{
    Accumulator acc;
    acc.Reset(2.0);
    double t = 0.0;
    for (int i = 0; i < 100; i++)
    {
        Sample s;
        t += i == 50 ? 90.0 : (i % 3 ? 1.0 : 4.0); // the star lost for 90 s, and it comes back 20 px away
        s.time = t;
        s.ra = s.dec = 0.1 * t + (i >= 50 ? 20.0 : 0.0);
        acc.AddSample(s);
    }
    EXPECT_NEAR(acc.RaHighFreqRms(), 0.0, 1e-9);
    EXPECT_NEAR(acc.MaxRaRatePxPerSec(), 0.1, 1e-9);
}

TEST(GuidingAssistantAccumulator, PeaksAreLargestSampleToSampleDeltas)
{
    Accumulator acc;
    acc.Reset(2.0);
    const double ra[] = { 0.0, 0.1, 0.9, 0.8 }; // largest RA step 0.8
    const double dec[] = { 0.0, -0.3, -0.2, 0.2 }; // largest Dec step 0.4
    for (int i = 0; i < 4; i++)
        acc.AddSample(MakeSample(i, 2.0, ra[i], dec[i]));
    EXPECT_NEAR(acc.RaPeak(), 0.8, 1e-12);
    EXPECT_NEAR(acc.DecPeak(), 0.4, 1e-12);
}

TEST(GuidingAssistantAccumulator, MaxRaRateOfASteadyRamp)
{
    Accumulator acc;
    acc.Reset(1.0);
    for (int i = 0; i < 200; i++)
        acc.AddSample(MakeSample(i, 1.0, 0.05 * i, 0.0));
    EXPECT_NEAR(acc.MaxRaRatePxPerSec(), 0.05, 1e-9);
    EXPECT_TRUE(acc.MaxRaRateSignificant());
    EXPECT_GE(acc.RaPeakToPeak(), 0.0);
}

TEST(GuidingAssistantAccumulator, MaxRaRateIsTheMountsNotTheSeeings)
{
    // #354: with 1 px of seeing a mount without drift read 0.42 px/s. A periodic error of 10 px over 480 s moves at up
    // to 0.131 px/s.
    std::mt19937 rng(354);
    std::normal_distribution<double> seeing(0.0, 1.0);
    const int RUNS = 200;
    for (double cadence : { 1.0, 2.0, 5.0 })
        for (double seconds : { 120.0, 600.0 })
        {
            int stillSignificant = 0, movingSignificant = 0;
            double sumStill = 0.0, sumMoving = 0.0;
            for (int run = 0; run < RUNS; run++)
            {
                Accumulator still, moving;
                still.Reset(cadence);
                moving.Reset(cadence);
                for (int i = 0; i * cadence <= seconds; i++)
                {
                    double const noise = seeing(rng);
                    still.AddSample(MakeSample(i, cadence, noise, 0.0));
                    moving.AddSample(MakeSample(i, cadence, 10.0 * sin(2.0 * M_PI * i * cadence / 480.0) + noise, 0.0));
                }
                stillSignificant += still.MaxRaRateSignificant();
                movingSignificant += moving.MaxRaRateSignificant();
                sumStill += still.MaxRaRatePxPerSec() / RUNS;
                sumMoving += moving.MaxRaRatePxPerSec() / RUNS;
            }
            EXPECT_LT(sumStill, 0.05) << cadence << " s, " << seconds << " s run";
            EXPECT_NEAR(sumMoving, 0.131, 0.03) << cadence << " s, " << seconds << " s run";
            EXPECT_LE(stillSignificant, RUNS / 100) << cadence << " s, " << seconds << " s run";
            // 95 % of the 2-minute runs at 5 s, which have only 13 samples in a minute, and all of the others
            bool const few = cadence == 5.0 && seconds == 120.0;
            EXPECT_GE(movingSignificant, few ? RUNS * 88 / 100 : RUNS) << cadence << " s, " << seconds << " s run";
        }
}

TEST(GuidingAssistantAccumulator, MaxRaRateIsMeasuredOverMostOfAMinute)
{
    Accumulator acc;
    acc.Reset(2.0);
    for (int i = 0; i <= 40; i++)
    {
        acc.AddSample(MakeSample(i, 2.0, 0.1 * (i % 2), 0.0));
        EXPECT_EQ(acc.MaxRaRateMeasured(), i >= 24) << 2 * i << " s"; // 48 s
    }
}

TEST(GuidingAssistantAccumulator, ResetClearsEverything)
{
    Accumulator acc;
    acc.Reset(2.0);
    for (int i = 0; i < 10; i++)
        acc.AddSample(MakeSample(i, 2.0, 0.1 * i, 0.1 * i));
    acc.Reset(2.0);
    EXPECT_EQ(acc.Count(), 0u);
    EXPECT_EQ(acc.DecAxis().GetCount(), 0u);
    EXPECT_DOUBLE_EQ(acc.DecDriftPxPerMin(), 0.0);
}

// ---------------------------------------------------------------------------
// Polar alignment error: 3.8093 * |dec drift px/min| * scale, at any declination
// ---------------------------------------------------------------------------

TEST(GuidingAssistantMath, PolarAlignmentErrorFromDecDrift)
{
    EXPECT_NEAR(PolarAlignErrorArcmin(1.0, 2.0), 7.6186, 1e-9);
    EXPECT_NEAR(PolarAlignErrorArcmin(-1.0, 2.0), 7.6186, 1e-9); // sign-insensitive
}

TEST(GuidingAssistantMath, PolarAlignmentErrorOfARotatedSkyIsTheSameAtEveryDec)
{
    // #345: dividing by cos(dec) doubled it at Dec 60 and made it almost 6x at Dec 80. The sky turns about the true
    // pole (z); the mount's pole is 10' off, in the x-z plane, and it reads a star's Dec from its own pole. A 120 s
    // run at each hour angle: the largest result is the error, and none is more than it.
    const double trueErrorArcmin = 10.0;
    const double tilt = trueErrorArcmin / 60.0 * M_PI / 180.0;
    const double sidereal = 2.0 * M_PI / 86164.0905; // rad/s
    const double pxScale = 3.87;
    for (double decDeg : { -60.0, 0.0, 30.0, 60.0, 80.0 })
    {
        double const dec = decDeg * M_PI / 180.0;
        double largest = 0.0;
        for (int haDeg = 0; haDeg < 360; haDeg += 5)
        {
            Accumulator acc;
            acc.Reset(2.0);
            for (int i = 0; i <= 60; i++)
            {
                double const angle = haDeg * M_PI / 180.0 + sidereal * 2.0 * i;
                double const mountDec = asin(sin(dec) * cos(tilt) + cos(dec) * cos(angle) * sin(tilt));
                acc.AddSample(MakeSample(i, 2.0, 0.0, (mountDec - dec) * 180.0 / M_PI * 3600.0 / pxScale));
            }
            largest = std::max(largest, PolarAlignErrorArcmin(acc.DecDriftPxPerMin(), pxScale));
        }
        EXPECT_NEAR(largest, trueErrorArcmin, 0.02) << "Dec " << decDeg;
    }
}

// ---------------------------------------------------------------------------
// Min-move recommendation (dialog's GetMinMoveRecs)
// ---------------------------------------------------------------------------

namespace
{
AxisStats JitterDecAxis(int seconds, double amplitude, double driftPxPerMin = 0.0)
{
    AxisStats s;
    for (int t = 0; t <= seconds; t += 2)
        s.AddGuideInfo(t, Jitter(t / 2, amplitude) + driftPxPerMin * t / 60.0, 0);
    return s;
}

MinMoveInputs Inputs(double pxScale = 1.0)
{
    MinMoveInputs in;
    in.pxScale = pxScale;
    in.multiStar = false;
    in.hpEncoders = false;
    in.smartDefaultDecMinMove = 0.42;
    return in;
}
} // namespace

TEST(GuidingAssistantMinMove, SeeingBasedFromDecScatter)
{
    // sigma ~0.2 px; pxscale < 1.5 -> x1.28 = ~0.257, rounded up to the next
    // 0.05 -> 0.30. RA = 65% of Dec (non-encoder mount), floor 0.1.
    MinMoveRecs r = ComputeMinMoveRecs(JitterDecAxis(120, 0.2), Inputs());
    EXPECT_TRUE(r.seeingBased);
    EXPECT_NEAR(r.seeingEstimatePx, 0.2, 0.01);
    EXPECT_NEAR(r.dec, 0.30, 1e-9);
    EXPECT_NEAR(r.ra, 0.195, 1e-9);
}

TEST(GuidingAssistantMinMove, LargeImageScaleUsesLargerMultiplier)
{
    // pxscale >= 1.5 -> x1.65: 0.2*1.65 = 0.33 -> 0.35
    MinMoveRecs r = ComputeMinMoveRecs(JitterDecAxis(120, 0.2), Inputs(2.0));
    EXPECT_TRUE(r.seeingBased);
    EXPECT_NEAR(r.dec, 0.35, 1e-9);
}

TEST(GuidingAssistantMinMove, EncoderMountUsesFullDecValueForRa)
{
    MinMoveInputs in = Inputs();
    in.hpEncoders = true;
    MinMoveRecs r = ComputeMinMoveRecs(JitterDecAxis(120, 0.2), in);
    EXPECT_NEAR(r.ra, r.dec, 1e-12);
}

TEST(GuidingAssistantMinMove, MultiStarShrinksEstimateAndFloor)
{
    // 0.9 * ~0.2 = ~0.18 -> x1.28 = ~0.232 -> 0.25; RA = 0.1625 (above 0.05 floor)
    MinMoveInputs in = Inputs();
    in.multiStar = true;
    MinMoveRecs r = ComputeMinMoveRecs(JitterDecAxis(120, 0.2), in);
    EXPECT_NEAR(r.dec, 0.25, 1e-9);
    EXPECT_NEAR(r.ra, 0.1625, 1e-9);
}

TEST(GuidingAssistantMinMove, RaFloorApplies)
{
    // tiny scatter -> dec rounds to 0.05, RA floor 0.1 (single star)
    MinMoveRecs r = ComputeMinMoveRecs(JitterDecAxis(120, 0.001), Inputs());
    EXPECT_NEAR(r.dec, 0.05, 1e-9);
    EXPECT_NEAR(r.ra, 0.1, 1e-9);
}

TEST(GuidingAssistantMinMove, AdviceIsCappedAtOneAndAQuarterArcsec)
{
    // 0.8 px * 1.65 = 1.32 -> 1.35 px at 2"/px = 2.7" -> 1.25" = 0.625 px, not the smart default of 0.42
    MinMoveRecs r = ComputeMinMoveRecs(JitterDecAxis(120, 0.8), Inputs(2.0));
    EXPECT_TRUE(r.seeingBased);
    EXPECT_NEAR(r.dec, 0.625, 1e-12);
    EXPECT_NEAR(r.ra, 0.625 * 0.65, 1e-12);
    // never below the smallest step of the advice
    EXPECT_NEAR(ComputeMinMoveRecs(JitterDecAxis(120, 0.2), Inputs(50.0)).dec, 0.05, 1e-12);
}

TEST(GuidingAssistantMinMove, AdviceNeverGoesDownWhenTheJitterGoesUp)
{
    // #352: at 3.87"/px, 0.5" of jitter gave 0.25 px and 0.8" gave 0.19 px, the smart default
    for (double pxScale : { 0.5, 1.0, 1.49, 1.5, 3.87, 10.0 })
        for (bool multiStar : { false, true })
            for (int seconds : { 120, 600 })
            {
                MinMoveInputs in = Inputs(pxScale);
                in.multiStar = multiStar;
                in.smartDefaultDecMinMove = 0.19;
                double lastDec = 0., lastRa = 0.;
                for (double arcsec = 0.05; arcsec < 5.; arcsec += 0.05)
                {
                    MinMoveRecs r = ComputeMinMoveRecs(JitterDecAxis(seconds, arcsec / pxScale), in);
                    ASSERT_GE(r.dec, lastDec) << pxScale << "\"/px, jitter " << arcsec << "\"";
                    ASSERT_GE(r.ra, lastRa) << pxScale << "\"/px, jitter " << arcsec << "\"";
                    lastDec = r.dec;
                    lastRa = r.ra;
                }
                EXPECT_NEAR(lastDec * pxScale, 1.25, 1e-9);
            }
}

TEST(GuidingAssistantMinMove, NoDataFallsBackToSmartDefault)
{
    AxisStats empty;
    MinMoveRecs r = ComputeMinMoveRecs(empty, Inputs());
    EXPECT_FALSE(r.seeingBased);
    EXPECT_NEAR(r.dec, 0.42, 1e-12);
    EXPECT_NEAR(r.ra, 0.42 * 0.65, 1e-12);
    EXPECT_DOUBLE_EQ(r.seeingEstimatePx, 0.);
}

TEST(GuidingAssistantMinMove, LongRunRemovesDriftUsingSlidingWindows)
{
    // 6 minutes with a strong 3 px/min dec drift on top of 0.2 px jitter: the
    // raw scatter is several px, but the windowed drift-corrected RMS stays
    // the jitter: 0.2 * 1.28 rounds up to 0.30.
    AxisStats dec = JitterDecAxis(360, 0.2, 3.0);
    ASSERT_GT(dec.GetSigma(), 3.0);
    MinMoveRecs r = ComputeMinMoveRecs(dec, Inputs());
    EXPECT_TRUE(r.seeingBased);
    EXPECT_NEAR(r.seeingEstimatePx, 0.2, 0.01);
    EXPECT_NEAR(r.dec, 0.30, 1e-9);
}

// ---------------------------------------------------------------------------
// #344: a gap in the samples (a lost star) or a step of their clock. The next
// 2-minute window used to start at the last sample at or before its target
// time; with no sample in that minute it was the sample before the gap, where
// the window had started already, and the search never ended.
// ---------------------------------------------------------------------------

namespace
{
// Jitter on Dec every `cadence` s for `seconds`, without the samples in [gapStart, gapStart + gapSecs)
AxisStats GappedDecAxis(double seconds, double cadence, double gapStart, double gapSecs, double amplitude = 0.2)
{
    AxisStats s;
    int i = 0;
    for (double t = 0.; t <= seconds; t += cadence, i++)
        if (t < gapStart || t >= gapStart + gapSecs)
            s.AddGuideInfo(t, Jitter(i, amplitude), 0);
    return s;
}
} // namespace

TEST(GuidingAssistantMinMoveGaps, EndsForEveryGapLengthAndPlace)
{
    for (double seconds : { 150., 300., 600. })
        for (double gapSecs = 30.; gapSecs <= 130.; gapSecs += 5.)
            for (double gapStart = 0.; gapStart < seconds; gapStart += 3.7)
            {
                AxisStats dec = GappedDecAxis(seconds, 1.5, gapStart, gapSecs);
                if (dec.GetCount() < 10)
                    continue;
                MinMoveRecs r = ComputeMinMoveRecs(dec, Inputs());
                ASSERT_TRUE(r.seeingBased) << seconds << " s, gap of " << gapSecs << " s at " << gapStart;
                ASSERT_NEAR(r.seeingEstimatePx, 0.2, 0.03) << seconds << " s, gap of " << gapSecs << " s at " << gapStart;
            }
}

TEST(GuidingAssistantMinMoveGaps, EndsForAClockStepEitherWay)
{
    for (double step : { -600., -90., -60., -5., 5., 60., 90., 600. })
        for (int at = 1; at < 300; at += 7)
        {
            AxisStats dec;
            for (int i = 0; i < 300; i++)
                dec.AddGuideInfo(2. * i + (i >= at ? step : 0.), Jitter(i, 0.2), 0);
            MinMoveRecs r = ComputeMinMoveRecs(dec, Inputs());
            ASSERT_TRUE(r.seeingBased) << "step of " << step << " s at sample " << at;
            ASSERT_NEAR(r.seeingEstimatePx, 0.2, 0.03) << "step of " << step << " s at sample " << at;
        }
}

TEST(GuidingAssistantMinMoveGaps, AWindowDoesNotSpanALongGap)
{
    // The star comes back 5 px away after 40 s (a cloud, and unguided drift): a window across the gap reads the
    // jump as scatter, so no estimate may come from one. No stretch here is 96 s long, so each window that a
    // longer rule would accept crosses a gap: the longest stretch gives the answer.
    AxisStats dec;
    int i = 0;
    for (int stretch = 0; stretch < 4; stretch++)
        for (int t = 0; t <= 80; t += 2, i++)
            dec.AddGuideInfo(120. * stretch + t, 5. * stretch + Jitter(i, 0.2), 0);
    MinMoveRecs r = ComputeMinMoveRecs(dec, Inputs());
    EXPECT_TRUE(r.seeingBased);
    EXPECT_NEAR(r.seeingEstimatePx, 0.2, 0.01);
}

TEST(GuidingAssistantMinMoveGaps, AShortRunDoesNotSpanALongGapEither)
{
    AxisStats dec;
    int i = 0;
    for (int t = 0; t <= 60; t += 2, i++)
        dec.AddGuideInfo(t, Jitter(i, 0.2), 0);
    for (int t = 100; t <= 120; t += 2, i++)
        dec.AddGuideInfo(t, 5. + Jitter(i, 0.2), 0);
    MinMoveRecs r = ComputeMinMoveRecs(dec, Inputs());
    EXPECT_TRUE(r.seeingBased);
    EXPECT_NEAR(r.seeingEstimatePx, 0.2, 0.01);
}

TEST(GuidingAssistantMinMoveGaps, AShortGapStaysInsideItsWindow)
{
    // a few lost frames: the same estimate as without them
    MinMoveRecs whole = ComputeMinMoveRecs(GappedDecAxis(600., 2., 0., 0.), Inputs());
    MinMoveRecs gapped = ComputeMinMoveRecs(GappedDecAxis(600., 2., 200., 10.), Inputs());
    EXPECT_NEAR(gapped.seeingEstimatePx, whole.seeingEstimatePx, 0.01);
    EXPECT_DOUBLE_EQ(gapped.dec, whole.dec);
}

// ---------------------------------------------------------------------------
// Exposure recommendation (dialog's MakeRecommendations)
// ---------------------------------------------------------------------------

TEST(GuidingAssistantExposure, DriftLimitedRangeForNonEncoderMount)
{
    // drift_exp = ceil((0.5/0.1)/0.5)*0.5 = 5; min = max(1, min(5, 2)) = 2;
    // 5 > 2 and 5 >= ideal max 4 -> max = 4
    ExposureRange e = RecommendExposure(0.5, 0.1, false);
    EXPECT_DOUBLE_EQ(e.min, 2.0);
    EXPECT_DOUBLE_EQ(e.max, 4.0);

    // drift_exp = 3 -> min 2, max = max(3, 2 + 2) = 4
    e = RecommendExposure(0.3, 0.1, false);
    EXPECT_DOUBLE_EQ(e.min, 2.0);
    EXPECT_DOUBLE_EQ(e.max, 4.0);

    // drift_exp = 1.5 -> min = 1.5, not greater than min -> max = 3.5
    e = RecommendExposure(0.15, 0.1, false);
    EXPECT_DOUBLE_EQ(e.min, 1.5);
    EXPECT_DOUBLE_EQ(e.max, 3.5);

    // drift_exp below 1 s is clamped to 1 s
    e = RecommendExposure(0.01, 0.1, false);
    EXPECT_DOUBLE_EQ(e.min, 1.0);
    EXPECT_DOUBLE_EQ(e.max, 3.0);
}

TEST(GuidingAssistantExposure, NoRaMotionUsesIdealRange)
{
    ExposureRange e = RecommendExposure(0.5, 0.0, false);
    EXPECT_DOUBLE_EQ(e.min, 2.0);
    EXPECT_DOUBLE_EQ(e.max, 4.0);
}

TEST(GuidingAssistantExposure, EncoderMountRecommendsFourToEight)
{
    ExposureRange e = RecommendExposure(0.5, 0.1, true);
    EXPECT_DOUBLE_EQ(e.min, 4.0);
    EXPECT_DOUBLE_EQ(e.max, 8.0);
}

TEST(GuidingAssistantExposure, DriftLimitingExposure)
{
    EXPECT_NEAR(DriftLimitingExposure(0.3, 0.1), 3.0, 1e-9);
    EXPECT_DOUBLE_EQ(DriftLimitingExposure(0.3, 0.0), 0.0);
}

// ---------------------------------------------------------------------------
// Dec backlash
// ---------------------------------------------------------------------------

TEST(GuidingAssistantBacklash, ClassifiesAndRoundsDownToTenMs)
{
    BacklashRec r = RecommendBacklash(1234, false);
    EXPECT_EQ(r.advice, BacklashAdvice::Compensate);
    EXPECT_EQ(r.recommendedMs, 1230);
    EXPECT_TRUE(r.applicable);

    r = RecommendBacklash(50, false);
    EXPECT_EQ(r.advice, BacklashAdvice::Small);
    EXPECT_EQ(r.recommendedMs, 50);
    EXPECT_FALSE(r.applicable);

    r = RecommendBacklash(5, false); // never recommends less than 10 ms
    EXPECT_EQ(r.recommendedMs, 10);

    r = RecommendBacklash(0, false);
    EXPECT_EQ(r.advice, BacklashAdvice::Small);
    EXPECT_EQ(r.recommendedMs, 0);

    r = RecommendBacklash(3500, false);
    EXPECT_EQ(r.advice, BacklashAdvice::TooLarge);
    EXPECT_FALSE(r.applicable);

    r = RecommendBacklash(3000, false); // the limit itself is still compensable
    EXPECT_EQ(r.advice, BacklashAdvice::Compensate);

    r = RecommendBacklash(1000, true);
    EXPECT_EQ(r.advice, BacklashAdvice::Encoders);
    EXPECT_FALSE(r.applicable);
}

TEST(GuidingAssistantBacklash, ApplyNeedsMoreThan100Ms)
{
    // the dialog only enables "Apply" for a recommendation > 100 ms
    EXPECT_FALSE(RecommendBacklash(105, false).applicable); // rounds to 100
    EXPECT_TRUE(RecommendBacklash(110, false).applicable);
}

TEST(GuidingAssistantBacklash, SingleDirectionFollowsDecDrift)
{
    EXPECT_EQ(SingleDirectionDecGuideMode(0.5), DecDirection::South);
    EXPECT_EQ(SingleDirectionDecGuideMode(0.0), DecDirection::South);
    EXPECT_EQ(SingleDirectionDecGuideMode(-0.5), DecDirection::North);
}

TEST(GuidingAssistantBacklash, LikelyBacklash)
{
    LikelyBacklashInputs in;
    in.bltCompleted = false;
    in.bltMs = 0;
    in.compPulseMs = 0;
    in.decModeAutoOrNone = true;
    in.calHasDecSteps = false;
    in.calNorthDist = 0;
    in.calSouthDist = 0;
    EXPECT_FALSE(LikelyBacklash(in));

    LikelyBacklashInputs bigBlt = in;
    bigBlt.bltCompleted = true;
    bigBlt.bltMs = 3500;
    EXPECT_TRUE(LikelyBacklash(bigBlt));

    LikelyBacklashInputs bigComp = in;
    bigComp.compPulseMs = 3500;
    EXPECT_TRUE(LikelyBacklash(bigComp));

    LikelyBacklashInputs oneWay = in;
    oneWay.decModeAutoOrNone = false;
    EXPECT_TRUE(LikelyBacklash(oneWay));

    LikelyBacklashInputs cal = in;
    cal.calHasDecSteps = true;
    cal.calNorthDist = 20.0;
    cal.calSouthDist = 1.5; // <= 10% of north
    EXPECT_TRUE(LikelyBacklash(cal));
    cal.calSouthDist = 15.0;
    EXPECT_FALSE(LikelyBacklash(cal));
}

// ---------------------------------------------------------------------------
// Polar-alignment, Dec algorithm and binning advice
// ---------------------------------------------------------------------------

TEST(GuidingAssistantMath, PolarAlignmentAdvice)
{
    EXPECT_EQ(RecommendPolarAlignment(4.0, false), PaAdvice::None);
    EXPECT_EQ(RecommendPolarAlignment(7.0, false), PaAdvice::Improve);
    EXPECT_EQ(RecommendPolarAlignment(12.0, false), PaAdvice::Redo);
    // likely backlash: only errors above 10' are worth mentioning
    EXPECT_EQ(RecommendPolarAlignment(7.0, true), PaAdvice::None);
    EXPECT_EQ(RecommendPolarAlignment(12.0, true), PaAdvice::Redo);
    // boundaries as the dialog draws them: from 10' the stronger advice, but
    // with likely backlash only strictly above 10'
    EXPECT_EQ(RecommendPolarAlignment(5.0, false), PaAdvice::None);
    EXPECT_EQ(RecommendPolarAlignment(10.0, false), PaAdvice::Redo);
    EXPECT_EQ(RecommendPolarAlignment(10.0, true), PaAdvice::None);
}

TEST(GuidingAssistantMath, Lowpass2ForDecOnlyReplacesResistSwitch)
{
    EXPECT_TRUE(RecommendLowpass2ForDec(true, false, "ResistSwitch"));
    EXPECT_TRUE(RecommendLowpass2ForDec(false, true, "ResistSwitch"));
    EXPECT_FALSE(RecommendLowpass2ForDec(false, false, "ResistSwitch"));
    EXPECT_FALSE(RecommendLowpass2ForDec(true, true, "Lowpass2"));
}

TEST(GuidingAssistantMath, RecommendedBinningReachesTargetScale)
{
    std::vector<int> choices = { 1, 2, 3, 4 };
    EXPECT_EQ(RecommendedBinning(0.3, 1, 0.5, choices, 4), 2);
    EXPECT_EQ(RecommendedBinning(0.6, 2, 0.5, choices, 4), 2); // 0.3"/px at bin 1
    EXPECT_EQ(RecommendedBinning(0.1, 1, 0.5, choices, 4), 4); // unreachable -> max
}

// ---------------------------------------------------------------------------
// Recommend(): the full recommendation set from one input snapshot
// ---------------------------------------------------------------------------

namespace
{
RecommendationInputs BaseInputs()
{
    RecommendationInputs in;
    in.pxScale = 1.0;
    in.hpEncoders = false;
    in.multiStar = false;
    in.smartDefaultDecMinMove = 0.42;
    in.raHighFreqRms = 0.5;
    in.maxRaRatePxPerSec = 0.1;
    in.decDriftPxPerMin = 0.2;
    in.polarAlignErrorArcmin = 2.0;
    in.avgSnr = 30.0;
    in.starHfd = 3.0;
    in.currBinning = 1;
    in.maxBinning = 4;
    in.binningChoices = { 1, 2, 3, 4 };
    in.suspectCalibration = false;
    in.raAlgoHasMinMove = true;
    in.decAlgoHasMinMove = true;
    in.decAlgoClass = "ResistSwitch";
    in.bltCompleted = false;
    in.backlashMs = 0;
    in.likely.bltCompleted = false;
    in.likely.bltMs = 0;
    in.likely.compPulseMs = 0;
    in.likely.decModeAutoOrNone = true;
    in.likely.calHasDecSteps = false;
    in.likely.calNorthDist = 0;
    in.likely.calSouthDist = 0;
    return in;
}
} // namespace

TEST(GuidingAssistantRecommend, NoDriftIsOnlySaidAfterALongEnoughRun)
{
    // #354: a run stopped after five samples said "not limited by drift" of a mount that drifts
    RecommendationInputs in = BaseInputs();
    in.raRateMeasured = false;
    EXPECT_FALSE(Recommend(JitterDecAxis(120, 0.2), in).driftUnknown); // a significant drift is known
    in.maxRaRatePxPerSec = 0.;
    Recommendations r = Recommend(JitterDecAxis(120, 0.2), in);
    EXPECT_TRUE(r.driftUnknown);
    EXPECT_DOUBLE_EQ(r.driftLimitingExposure, 0.);
    in.raRateMeasured = true;
    EXPECT_FALSE(Recommend(JitterDecAxis(120, 0.2), in).driftUnknown);
}

TEST(GuidingAssistantRecommend, QuietSessionRecommendsMinMoveAndExposureOnly)
{
    Recommendations r = Recommend(JitterDecAxis(120, 0.2), BaseInputs());
    EXPECT_NEAR(r.minMove.dec, 0.30, 1e-9);
    EXPECT_NEAR(r.minMove.ra, 0.195, 1e-9);
    EXPECT_DOUBLE_EQ(r.exposure.min, 2.0);
    EXPECT_DOUBLE_EQ(r.exposure.max, 4.0);
    // drift-limiting exposure is refined with the RA min-move: 0.195 / 0.1
    EXPECT_NEAR(r.driftLimitingExposure, 1.95, 1e-9);
    EXPECT_TRUE(r.raMinMove);
    EXPECT_TRUE(r.decMinMove);
    EXPECT_FALSE(r.recommendBinning);
    EXPECT_FALSE(r.recalibrate);
    EXPECT_FALSE(r.brighterStar);
    EXPECT_EQ(r.pa, PaAdvice::None);
    EXPECT_FALSE(r.improveFocus);
    EXPECT_FALSE(r.hasBacklash);
    EXPECT_FALSE(r.decAlgoLowpass2);
}

TEST(GuidingAssistantRecommend, FlagsProblems)
{
    RecommendationInputs in = BaseInputs();
    in.pxScale = 0.3; // oversampled -> bin 2
    in.avgSnr = 6.0; // faint star
    in.polarAlignErrorArcmin = 12.0;
    in.suspectCalibration = true;
    Recommendations r = Recommend(JitterDecAxis(120, 0.2), in);
    EXPECT_TRUE(r.recommendBinning);
    EXPECT_EQ(r.binning, 2);
    EXPECT_TRUE(r.brighterStar);
    EXPECT_EQ(r.pa, PaAdvice::Redo);
    EXPECT_TRUE(r.recalibrate);

    in = BaseInputs();
    in.pxScale = 2.0;
    in.starHfd = 5.0;
    r = Recommend(JitterDecAxis(120, 0.2), in);
    EXPECT_TRUE(r.improveFocus);
}

TEST(GuidingAssistantRecommend, AlgorithmsWithoutMinMoveGetNoMinMoveAdvice)
{
    RecommendationInputs in = BaseInputs();
    in.raAlgoHasMinMove = false;
    in.decAlgoHasMinMove = false;
    Recommendations r = Recommend(JitterDecAxis(120, 0.2), in);
    EXPECT_FALSE(r.raMinMove);
    EXPECT_FALSE(r.decMinMove);
}

TEST(GuidingAssistantRecommend, BacklashResultDrivesCompAndDecAlgorithm)
{
    RecommendationInputs in = BaseInputs();
    in.bltCompleted = true;
    in.backlashMs = 1234;
    Recommendations r = Recommend(JitterDecAxis(120, 0.2), in);
    EXPECT_TRUE(r.hasBacklash);
    EXPECT_EQ(r.backlash.advice, BacklashAdvice::Compensate);
    EXPECT_EQ(r.backlash.recommendedMs, 1230);
    EXPECT_FALSE(r.decAlgoLowpass2); // real backlash -> keep ResistSwitch

    in.backlashMs = 40; // negligible backlash -> Lowpass2 suits Dec better
    r = Recommend(JitterDecAxis(120, 0.2), in);
    EXPECT_EQ(r.backlash.advice, BacklashAdvice::Small);
    EXPECT_TRUE(r.decAlgoLowpass2);

    in.backlashMs = 4000;
    in.decDriftPxPerMin = -0.3;
    r = Recommend(JitterDecAxis(120, 0.2), in);
    EXPECT_EQ(r.backlash.advice, BacklashAdvice::TooLarge);
    EXPECT_EQ(r.singleDirection, DecDirection::North);
}

TEST(GuidingAssistantRecommend, EncoderMountRecommendsLowpass2WithoutBacklashTest)
{
    RecommendationInputs in = BaseInputs();
    in.hpEncoders = true;
    Recommendations r = Recommend(JitterDecAxis(120, 0.2), in);
    EXPECT_TRUE(r.decAlgoLowpass2);
    EXPECT_DOUBLE_EQ(r.exposure.min, 4.0);
    EXPECT_DOUBLE_EQ(r.exposure.max, 8.0);
}

// ---------------------------------------------------------------------------
// guiding_assistant_apply: request parsing / ordering, and the failure message
// ---------------------------------------------------------------------------

TEST(GuidingAssistantApply, PlansInDependencyOrderWithoutDuplicates)
{
    std::vector<ApplyItem> plan;
    std::string bad;
    ASSERT_TRUE(PlanApply(
        { "min_move_dec", "dec_guide_mode", "dec_algorithm", "exposure", "min_move_dec", "min_move_ra", "dec_backlash" }, &plan,
        &bad));
    // switching the Dec algorithm resets its min-move, so it must come first
    std::vector<ApplyItem> expected = { ApplyItem::Exposure,   ApplyItem::MinMoveRa,   ApplyItem::DecAlgorithm,
                                        ApplyItem::MinMoveDec, ApplyItem::DecBacklash, ApplyItem::DecGuideMode };
    EXPECT_EQ(plan, expected);
}

TEST(GuidingAssistantApply, RejectsUnknownNamesAndEmptyRequests)
{
    std::vector<ApplyItem> plan;
    std::string bad;
    EXPECT_FALSE(PlanApply({ "min_move_ra", "aggressiveness" }, &plan, &bad));
    EXPECT_EQ(bad, "aggressiveness");
    EXPECT_FALSE(PlanApply({}, &plan, &bad));
}

TEST(GuidingAssistantApply, ItemNamesRoundTrip)
{
    for (ApplyItem item : { ApplyItem::Exposure, ApplyItem::MinMoveRa, ApplyItem::DecAlgorithm, ApplyItem::MinMoveDec,
                            ApplyItem::DecBacklash, ApplyItem::DecGuideMode })
    {
        std::vector<ApplyItem> plan;
        std::string bad;
        ASSERT_TRUE(PlanApply({ ApplyItemName(item) }, &plan, &bad));
        ASSERT_EQ(plan.size(), 1u);
        EXPECT_EQ(plan[0], item);
    }
}

TEST(GuidingAssistantApply, FailureMessageNamesFailedItemAndWhatWasAlreadySaved)
{
    EXPECT_EQ(
        ApplyFailureMessage(ApplyItem::DecAlgorithm, "Lowpass2 not available", { ApplyItem::Exposure, ApplyItem::MinMoveRa }),
        "dec_algorithm: Lowpass2 not available; already applied and saved: exposure, min_move_ra");
    EXPECT_EQ(ApplyFailureMessage(ApplyItem::Exposure, "no exposure in range", {}),
              "exposure: no exposure in range; nothing was applied");
}

// ---------------------------------------------------------------------------
// Non-finite guards: samples that all share one time give a 0/0 drift fit.
// Nothing may come out as NaN/inf (it would be written into the JSON status
// and events).
// ---------------------------------------------------------------------------

TEST(GuidingAssistantFinite, DecDriftIsZeroWhileAllSamplesShareOneTime)
{
    Accumulator acc;
    acc.Reset(0.5);
    for (int i = 0; i < 3; i++)
    {
        Sample s = MakeSample(i, 0.25, 0.1 * i, 0.2 * i);
        s.time = 7.0;
        acc.AddSample(s);
    }
    ASSERT_EQ(acc.Count(), 3u);
    EXPECT_TRUE(std::isfinite(acc.DecDriftPxPerMin()));
    EXPECT_DOUBLE_EQ(acc.DecDriftPxPerMin(), 0.0);
    EXPECT_TRUE(std::isfinite(PolarAlignErrorArcmin(acc.DecDriftPxPerMin(), 1.5)));
}

TEST(GuidingAssistantFinite, PolarAlignErrorIsZeroForNonFiniteInput)
{
    EXPECT_DOUBLE_EQ(PolarAlignErrorArcmin(std::nan(""), 1.5), 0.0);
    EXPECT_DOUBLE_EQ(PolarAlignErrorArcmin(1.0, std::numeric_limits<double>::infinity()), 0.0);
}

TEST(GuidingAssistantFinite, MinMoveStaysFiniteWithZeroTimeSpread)
{
    AxisStats dec;
    for (int i = 0; i < 4; i++)
        dec.AddGuideInfo(0, Jitter(i, 0.2), 0);
    MinMoveRecs r = ComputeMinMoveRecs(dec, Inputs());
    EXPECT_TRUE(std::isfinite(r.dec));
    EXPECT_TRUE(std::isfinite(r.ra));
    EXPECT_TRUE(std::isfinite(r.seeingEstimatePx));
}

TEST(GuidingAssistantFinite, FiniteOrZero)
{
    EXPECT_DOUBLE_EQ(FiniteOrZero(1.25), 1.25);
    EXPECT_DOUBLE_EQ(FiniteOrZero(-3.0), -3.0);
    EXPECT_DOUBLE_EQ(FiniteOrZero(std::nan("")), 0.0);
    EXPECT_DOUBLE_EQ(FiniteOrZero(std::numeric_limits<double>::infinity()), 0.0);
    EXPECT_DOUBLE_EQ(FiniteOrZero(-std::numeric_limits<double>::infinity()), 0.0);
}

// ---------------------------------------------------------------------------
// guiding_assistant_apply only writes results into the session they were
// measured in: same profile, same (never reconnected) camera and mount.
// ---------------------------------------------------------------------------

TEST(GuidingAssistantApply, SessionMustMatchTheRun)
{
    SessionStamp run;
    run.profileId = 3;
    run.gearConnects = 7;
    run.mountId = 0x1000;
    run.cameraId = 0x2000;
    run.mountConnected = true;
    run.cameraConnected = true;

    SessionStamp now = run;
    EXPECT_TRUE(SameSession(run, now, nullptr));

    std::string why;
    now = run;
    now.profileId = 4;
    EXPECT_FALSE(SameSession(run, now, &why));
    EXPECT_NE(why.find("profile"), std::string::npos);

    now = run;
    now.gearConnects = 8; // camera or mount (re)connected since the run
    EXPECT_FALSE(SameSession(run, now, &why));
    EXPECT_NE(why.find("reconnected"), std::string::npos);

    now = run;
    now.mountId = 0x3000; // a different mount object (gear re-selected)
    EXPECT_FALSE(SameSession(run, now, &why));

    now = run;
    now.cameraConnected = false;
    EXPECT_FALSE(SameSession(run, now, &why));
    EXPECT_NE(why.find("disconnected"), std::string::npos);
}

// ---------------------------------------------------------------------------
// Backlash test outcome: the "Backlash=" guide-log text the dialog has always
// written, and the outcome name guiding_assistant_get_status reports.
// ---------------------------------------------------------------------------

TEST(GuidingAssistantBacklash, OutcomeNames)
{
    EXPECT_STREQ(BacklashOutcomeName(BacklashOutcome::NotRun), "");
    EXPECT_STREQ(BacklashOutcomeName(BacklashOutcome::Valid), "valid");
    EXPECT_STREQ(BacklashOutcomeName(BacklashOutcome::Impaired), "impaired");
    EXPECT_STREQ(BacklashOutcomeName(BacklashOutcome::Aborted), "aborted");
}

TEST(GuidingAssistantBacklash, OnlyUsableOutcomesHaveAResult)
{
    EXPECT_TRUE(BacklashOutcomeUsable(BacklashOutcome::Valid));
    EXPECT_TRUE(BacklashOutcomeUsable(BacklashOutcome::Impaired));
    EXPECT_FALSE(BacklashOutcomeUsable(BacklashOutcome::Aborted));
    EXPECT_FALSE(BacklashOutcomeUsable(BacklashOutcome::NotRun));
}

TEST(GuidingAssistantBacklash, ValidResultLogText)
{
    // "%s %d  +/-  %0.0f ms (%0.1f  +/-  %0.1f arc-sec)", as the dialog writes it
    EXPECT_EQ(BacklashLogText(BacklashOutcome::Valid, 640, 35.4, 2.12, 0.31), " 640  +/-  35 ms (2.1  +/-  0.3 arc-sec)");
}

TEST(GuidingAssistantBacklash, ValidResultOfAtLeastFiveSecondsIsALowerBound)
{
    EXPECT_FALSE(BacklashIsLowerBound(BacklashOutcome::Valid, 4999));
    EXPECT_TRUE(BacklashIsLowerBound(BacklashOutcome::Valid, 5000));
    EXPECT_EQ(BacklashLogText(BacklashOutcome::Valid, 5200, 120.0, 16.04, 0.36),
              ">= 5200  +/-  120 ms (16.0  +/-  0.4 arc-sec)");
}

TEST(GuidingAssistantBacklash, ImpairedResultLogText)
{
    // star ran out of room going north: a lower bound without a sigma
    EXPECT_TRUE(BacklashIsLowerBound(BacklashOutcome::Impaired, 1200));
    EXPECT_EQ(BacklashLogText(BacklashOutcome::Impaired, 1200, 80.0, 3.0, 0.5), ">= 1200  +/-  ms (test impaired)");
}

TEST(GuidingAssistantBacklash, NegativeResultsAreShownAsZero)
{
    EXPECT_EQ(BacklashLogText(BacklashOutcome::Valid, -20, 12.0, -0.5, 0.2), " 0  +/-  12 ms (0.0  +/-  0.2 arc-sec)");
    EXPECT_EQ(BacklashLogText(BacklashOutcome::Impaired, -20, 0.0, 0.0, 0.0), ">= 0  +/-  ms (test impaired)");
}

TEST(GuidingAssistantBacklash, NoLogTextWithoutAUsableResult)
{
    // the dialog writes no "Backlash=" line when the test was aborted or failed
    EXPECT_EQ(BacklashLogText(BacklashOutcome::Aborted, 640, 35.0, 2.0, 0.3), "");
    EXPECT_EQ(BacklashLogText(BacklashOutcome::NotRun, 0, 0.0, 0.0, 0.0), "");
}
