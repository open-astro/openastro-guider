// The calibration under a drifting star, lost frames, failed guide pulses and
// RA backlash (#349), closed loop on a SimMount.
//
// The code before took each axis's angle and rate from the first and last
// point of its leg, so everything the star drifted in between counted as pulse
// movement, a pulse the mount refused counted as sent, and a cloud made both
// worse. LegacyTwin.StarDriftSpoiledTheCalibration keeps that behaviour on the
// frozen twin; the other tests hold the run to the issue's limits: angles
// within 0.5 deg and rates within 1 %.

#include <gtest/gtest.h>

#include "calibration_sanity.h"
#include "extracted_run.h"
#include "harness.h"
#include "legacy/legacy_twin.h"
#include "sim_mount.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

using namespace closed_loop;

namespace
{

constexpr double kPxScale = 1.934; // arcsec/px: FL 400 mm, 3.75 um
constexpr double kAngleTolDeg = 0.5;
constexpr double kRateTolPct = 1.0;

// The audit profile's mount with the star drifting driftArcsecPerMin toward driftDirDeg
SimMountConfig DriftingMount(double driftArcsecPerMin, double driftDirDeg = 0.)
{
    SimMountConfig c;
    const double pxPerS = driftArcsecPerMin / kPxScale / 60.;
    c.driftXPxPerS = pxPerS * std::cos(Radians(driftDirDeg));
    c.driftYPxPerS = pxPerS * std::sin(Radians(driftDirDeg));
    return c;
}

template<class Run>
CalOutcome Calibrate(const SimMountConfig& cfg, const Settings& s = Settings(), const FrameHook<Run>& hook = nullptr)
{
    SimMount sim(cfg);
    return RunCalibration<Run>(sim, s, 2000, hook);
}

// How far a calibration is from the mount's truth: degrees and percent
struct Errors
{
    double xAngle, yAngle, xRate, yRate;
};

Errors ErrorsOf(const CalOutcome& o, const SimMountConfig& c)
{
    const SimMount truth(c);
    const Measured& m = o.measured;
    return { Degrees(NormAngle(m.xAngle - truth.ExpectedXAngle())), Degrees(NormAngle(m.yAngle - truth.ExpectedYAngle())),
             100. * (m.xRate / truth.RaPxPerMs() - 1.), 100. * (m.yRate / truth.DecPxPerMs() - 1.) };
}

void ExpectAccurate(const CalOutcome& o, const SimMountConfig& c)
{
    ASSERT_EQ(o.outcome, Outcome::Complete);
    const Errors e = ErrorsOf(o, c);
    EXPECT_LT(std::fabs(e.xAngle), kAngleTolDeg);
    EXPECT_LT(std::fabs(e.yAngle), kAngleTolDeg);
    EXPECT_LT(std::fabs(e.xRate), kRateTolPct);
    EXPECT_LT(std::fabs(e.yRate), kRateTolPct);
}

int CountDebug(const CalOutcome& o, const std::string& fragment)
{
    int n = 0;
    for (const Event& e : o.events)
        n += e.kind == Event::Debug && e.text.find(fragment) != std::string::npos;
    return n;
}

int LegsRepeated(const CalOutcome& o)
{
    return CountDebug(o, "going back to measure the leg again");
}

// The frame the run logged step of the leg on, -1 when it did not
int FrameOfStep(const CalOutcome& o, const std::string& leg, int step)
{
    for (const Event& e : o.events)
        if (e.kind == Event::LogStep && e.text == leg && e.step == step)
            return e.frame;
    return -1;
}

// A cloud before frame at: the star is lost on frames frames and is somewhere else after them
FrameHook<ExtractedRun> Cloud(int at, int frames, double movedX, double movedY)
{
    return [=](int frame, Settings&, SimMount& sim, ExtractedRun&)
    {
        if (frame != at)
            return;
        sim.LoseFrames(frames);
        sim.Displace(movedX, movedY);
    };
}

} // namespace

TEST(LegacyTwin, StarDriftSpoiledTheCalibration)
{
    // The issue's numbers: 6 arcsec/min across the leg, clear sky and 3 lost frames for each good one
    SimMountConfig c = DriftingMount(6., 30. + 90.);
    Errors e = ErrorsOf(Calibrate<LegacyTwinRun>(c), c);
    EXPECT_GT(std::fabs(e.xAngle), 1.5);
    EXPECT_GT(std::fabs(e.yRate), 3.);
    c.lostPerFrame = 3;
    e = ErrorsOf(Calibrate<LegacyTwinRun>(c), c);
    EXPECT_GT(std::fabs(e.xAngle), 5.);
    EXPECT_GT(std::fabs(e.yRate), 9.);
}

TEST(CalibrationDrift, DriftIsNotCountedAsPulses)
{
    for (double drift : { 0., 1., 3., 6., 12., 20. })
        for (int dir = 0; dir < 360; dir += 45)
            for (int mirrored = 0; mirrored < 2; mirrored++)
                for (int fast = 0; fast < 2; fast++)
                {
                    SimMountConfig c = DriftingMount(drift, dir);
                    c.decMirrored = mirrored != 0;
                    c.nonOrthoDeg = 3.;
                    Settings s;
                    s.fastRecenter = fast != 0;
                    SCOPED_TRACE(std::to_string(drift) + " arcsec/min toward " + std::to_string(dir) + " mirrored " +
                                 std::to_string(mirrored) + " fast " + std::to_string(fast));
                    ExpectAccurate(Calibrate<ExtractedRun>(c, s), c);
                }
}

TEST(CalibrationDrift, DriftDoesNotPassForADeadDecAxis)
{
    // The drift alone carries the star over the North leg. Taken out, what is left is noise, not a Dec rate.
    // At 15 px/min and 5 s the drift is over half of the RA pulses too: the RA fit gives none, and nothing is taken out.
    for (double driftPxPerMin : { 6., 10., 15. })
        for (double exposureMs : { 2000., 5000. })
        {
            if (driftPxPerMin * exposureMs > 60000.)
                continue;
            SimMountConfig c;
            c.decBacklashMs = 1e9;
            c.noiseSigmaPx = 0.1;
            c.exposureMs = exposureMs;
            c.driftXPxPerS = driftPxPerMin / 60. * std::cos(2.);
            c.driftYPxPerS = driftPxPerMin / 60. * std::sin(2.);
            SCOPED_TRACE(std::to_string(driftPxPerMin) + " px/min, " + std::to_string(exposureMs) + " ms");
            CalOutcome o = Calibrate<ExtractedRun>(c);
            EXPECT_EQ(o.outcome, Outcome::Failed);
            EXPECT_TRUE(o.fail == Fail::DecDidNotMove || o.fail == Fail::BacklashClearingFailed);
        }
}

TEST(CalibrationDrift, RaPeriodicErrorIsNotDecMovement)
{
    // The RA error changes speed and direction between the legs, so what the RA legs saw of it is wrong for the North
    // leg. It is all along RA: the Dec rate, taken square to RA, only sees the RA angle it left.
    // In a few phases the RA error looks like a large backlash, the fit is refused, and no drift is taken out.
    double worst = 0.;
    double squares = 0.;
    int runs = 0;
    for (double arcsec : { 10., 20. })
        for (double exposureMs : { 2000., 4000. })
            for (int phase = 0; phase < 360; phase += 15)
            {
                SimMountConfig c = DriftingMount(2., 120.);
                c.raPeriodicErrorPx = arcsec / kPxScale;
                c.raPhaseDeg = phase;
                c.exposureMs = exposureMs;
                CalOutcome o = Calibrate<ExtractedRun>(c);
                ASSERT_EQ(o.outcome, Outcome::Complete) << arcsec << " " << exposureMs << " " << phase;
                const double error = ErrorsOf(o, c).yRate;
                worst = std::max(worst, std::fabs(error));
                squares += error * error;
                runs++;
            }
    EXPECT_LT(std::sqrt(squares / runs), 1.);
    EXPECT_LT(worst, 5.);
}

TEST(CalibrationDrift, RaPeriodicErrorIsNotAxesOffSquare)
{
    // 3.87 arcsec/px, a 288 s worm, +-15 arcsec, 4 s exposures: with RA's part of the drift taken out of the North leg
    // too, half of the phases read as axes more than 12.5 deg off square. Axes that are off are still told.
    for (double nonOrtho : { 0., 25. })
    {
        int alerts = 0;
        int runs = 0;
        for (int phase = 0; phase < 360; phase += 15)
        {
            SimMountConfig c;
            c.raPxPerMsAtEquator = c.decPxPerMs = 7.5 / 3.87 / 1000.;
            c.nonOrthoDeg = nonOrtho;
            c.raPeriodicErrorPx = 15. / 3.87;
            c.raPeriodS = 288.;
            c.raPhaseDeg = phase;
            c.exposureMs = 4000.;
            Settings s;
            s.stepMs = 1100;
            CalOutcome o = Calibrate<ExtractedRun>(c, s);
            ASSERT_EQ(o.outcome, Outcome::Complete) << phase;
            calibration_sanity::Input in;
            in.raStepCount = in.decStepCount = calibration_sanity::CAL_ALERT_MINSTEPS;
            in.xAngle = o.measured.xAngle;
            in.yAngle = o.measured.yAngle;
            in.yAngleOther = o.measured.yAngleRaDriftKept;
            in.xRate = in.yRate = o.measured.xRate;
            alerts += calibration_sanity::Classify(in).issue == calibration_sanity::Issue::Angle;
            runs++;
        }
        if (nonOrtho == 0.)
            EXPECT_EQ(alerts, 0);
        else
            EXPECT_GE(alerts, runs * 3 / 4);
    }
}

TEST(CalibrationDrift, LostFramesAreOnlyTime)
{
    // 1 frame in 4 good for the whole calibration: each measured leg is repeated once, and then goes on
    for (double drift : { 0., 6., 12. })
        for (int dir = 0; dir < 360; dir += 45)
        {
            SimMountConfig c = DriftingMount(drift, dir);
            c.lostPerFrame = 3;
            SCOPED_TRACE(std::to_string(drift) + " arcsec/min toward " + std::to_string(dir));
            CalOutcome o = Calibrate<ExtractedRun>(c);
            ExpectAccurate(o, c);
            EXPECT_EQ(LegsRepeated(o), 2);
        }
}

TEST(CalibrationDrift, AFewLostFramesDoNotRepeatALeg)
{
    // MAX_LOST_FRAMES in the West leg and as many in the North leg
    SimMountConfig c = DriftingMount(6., 75.);
    const CalOutcome clear = Calibrate<ExtractedRun>(c);
    const int west = FrameOfStep(clear, "West", 5);
    const int north = FrameOfStep(clear, "North", 5);
    CalOutcome o = Calibrate<ExtractedRun>(c, Settings(),
                                           [=](int frame, Settings&, SimMount& sim, ExtractedRun&)
                                           {
                                               if (frame == west || frame == north)
                                                   sim.LoseFrames(calibration_run::MAX_LOST_FRAMES);
                                           });
    ExpectAccurate(o, c);
    EXPECT_EQ(LegsRepeated(o), 0);
}

TEST(CalibrationDrift, ALegWithALongCloudIsMeasuredAgain)
{
    // the star comes back 9 px from where a steady drift would have it: the leg is unusable
    const SimMountConfig c = DriftingMount(6., 75.);
    const CalOutcome clear = Calibrate<ExtractedRun>(c);
    struct Case
    {
        const char *leg;
        int step;
        Dir back; // the return leg's direction, none after the East leg: the star is back already
    };
    for (const Case& tc : { Case { "West", 1, Dir::East }, Case { "West", 7, Dir::East }, Case { "East", 2, Dir::East },
                            Case { "North", 2, Dir::South }, Case { "North", 8, Dir::South } })
    {
        SCOPED_TRACE(std::string(tc.leg) + " step " + std::to_string(tc.step));
        const int at = FrameOfStep(clear, tc.leg, tc.step);
        ASSERT_GE(at, 0);
        CalOutcome o = Calibrate<ExtractedRun>(c, Settings(), Cloud(at, calibration_run::MAX_LOST_FRAMES + 1, 5., -7.5));
        ExpectAccurate(o, c);
        EXPECT_EQ(o.MoveTotal(Dir::West), o.MoveTotal(Dir::East));
        // the steps stored are the measured leg's only
        EXPECT_EQ(o.measured.raStepCount, clear.measured.raStepCount);
        EXPECT_EQ(FrameOfStep(o, "West", 0), 0);
        EXPECT_GT(o.MoveTotal(tc.back), clear.MoveTotal(tc.back));
        EXPECT_LT(o.measured.raSteps.size(), clear.measured.raSteps.size() + 2);
        EXPECT_LT(o.measured.decSteps.size(), clear.measured.decSteps.size() + 2);
    }
}

TEST(CalibrationDrift, CloudsNeverRepeatALegTwice)
{
    // 50 frames lost before every frame
    SimMountConfig c = DriftingMount(0.);
    c.lostPerFrame = 50;
    CalOutcome o = Calibrate<ExtractedRun>(c);
    ExpectAccurate(o, c);
    EXPECT_EQ(LegsRepeated(o), 2);
}

TEST(CalibrationDrift, RaBacklashIsNotDriftOrRate)
{
    for (double backlash : { 150., 600., 1500., 3000. })
        for (double drift : { 0., 6., 12. })
            for (int dir = 0; dir < 360; dir += 60)
                for (int fast = 0; fast < 2; fast++)
                {
                    SimMountConfig c = DriftingMount(drift, dir);
                    c.raBacklashMs = backlash;
                    Settings s;
                    s.fastRecenter = fast != 0;
                    SCOPED_TRACE(std::to_string(backlash) + " ms, " + std::to_string(drift) + " arcsec/min toward " +
                                 std::to_string(dir) + " fast " + std::to_string(fast));
                    ExpectAccurate(Calibrate<ExtractedRun>(c, s), c);
                }
}

TEST(CalibrationDrift, RaBacklashOverHalfTheEastLegIsNotFitted)
{
    // The East leg is 6.6 s of pulses. With most of it lost in the backlash, what is left cannot be told from drift:
    // the West leg's values are kept, which are right with no drift.
    for (double backlash : { 3500., 4000., 4500., 5000., 5500., 6500. })
        for (int fast = 0; fast < 2; fast++)
        {
            SimMountConfig c = DriftingMount(0.);
            c.raBacklashMs = backlash;
            Settings s;
            s.fastRecenter = fast != 0;
            SCOPED_TRACE(std::to_string(backlash) + " ms, fast " + std::to_string(fast));
            CalOutcome o = Calibrate<ExtractedRun>(c, s);
            ExpectAccurate(o, c);
            EXPECT_EQ(CountDebug(o, "RA fit over West and East: not usable"), 1);
        }
}

TEST(CalibrationDrift, ARepeatedWestLegStartsWithTheRaBacklash)
{
    SimMountConfig c = DriftingMount(6., 75.);
    c.raBacklashMs = 800.;
    CalOutcome o = Calibrate<ExtractedRun>(c, Settings(), Cloud(6, 20, 5., -7.5));
    EXPECT_EQ(LegsRepeated(o), 1);
    ExpectAccurate(o, c);
}

TEST(CalibrationDrift, NoiseWithoutDriftIsNotMadeWorse)
{
    // Centroid noise and no drift: what the extra drift term costs against the twin, which knows of no drift. The RA
    // result gains from every point of two legs; the Dec one pays a little for the drift taken out of its leg.
    constexpr int kSeeds = 1000;
    double run[4] = {}, twin[4] = {};
    for (int seed = 1; seed <= kSeeds; seed++)
    {
        SimMountConfig c = DriftingMount(0.);
        c.noiseSigmaPx = 0.2;
        c.seed = (uint64_t) seed;
        const Errors r = ErrorsOf(Calibrate<ExtractedRun>(c), c);
        const Errors t = ErrorsOf(Calibrate<LegacyTwinRun>(c), c);
        const double re[] = { r.xAngle, r.xRate, r.yAngle, r.yRate };
        const double te[] = { t.xAngle, t.xRate, t.yAngle, t.yRate };
        for (int i = 0; i < 4; i++)
        {
            run[i] += re[i] * re[i] / kSeeds;
            twin[i] += te[i] * te[i] / kSeeds;
        }
    }
    const char *names[] = { "xAngle", "xRate", "yAngle", "yRate" };
    const double limit[] = { 0.8, 0.8, 1.2, 1.2 };
    for (int i = 0; i < 4; i++)
    {
        const double ratio = std::sqrt(run[i] / twin[i]);
        EXPECT_LT(ratio, limit[i]) << names[i] << " rms " << std::sqrt(run[i]) << " twin " << std::sqrt(twin[i]);
        RecordProperty(names[i], std::to_string(std::sqrt(run[i])) + " twin " + std::to_string(std::sqrt(twin[i])));
    }
}

TEST(CalibrationDrift, TheReportedRaResultIsTheStoredOne)
{
    for (DecMode mode : { DecMode::Auto, DecMode::None })
        for (int ortho = 0; ortho < 2; ortho++)
        {
            SimMountConfig c = DriftingMount(6., 75.);
            Settings s;
            s.decMode = mode;
            s.assumeOrthogonal = ortho != 0;
            CalOutcome o = Calibrate<ExtractedRun>(c, s);
            SCOPED_TRACE("mode " + std::to_string((int) mode) + " ortho " + std::to_string(ortho));
            ASSERT_EQ(o.outcome, Outcome::Complete);
            const Event stored = o.Of(Event::SetCalibration).at(0);
            const std::vector<Event> direct = o.Of(Event::DirectComplete);
            ASSERT_EQ(direct.size(), mode == DecMode::None ? 1u : 2u);
            EXPECT_EQ(direct[0].text, "West");
            EXPECT_EQ(direct[0].angle, stored.angle);
            EXPECT_EQ(direct[0].rate, stored.rate);
            const Errors e = ErrorsOf(o, c);
            EXPECT_LT(std::fabs(e.xAngle), kAngleTolDeg);
            EXPECT_LT(std::fabs(e.xRate), kRateTolPct);
            if (mode == DecMode::None)
            {
                EXPECT_EQ(stored.yRate, RATE_UNCALIBRATED);
                continue;
            }
            EXPECT_EQ(direct[1].angle, stored.yAngle);
            EXPECT_EQ(direct[1].rate, stored.yRate);
            EXPECT_LT(std::fabs(e.yAngle), kAngleTolDeg);
            EXPECT_LT(std::fabs(e.yRate), kRateTolPct);
        }
}

TEST(CalibrationDrift, AnEastLegThatDoesNotMoveKeepsTheWestResult)
{
    // drift and a dead East leg look alike, so nothing is fitted; the East advisory still comes
    SimMountConfig c = DriftingMount(0.);
    c.raBacklashMs = 1e9;
    c.canPulseGuide = false;
    CalOutcome o = Calibrate<ExtractedRun>(c);
    ExpectAccurate(o, c);
    EXPECT_TRUE(o.HasDebug("RA fit over West and East: not usable"));
    EXPECT_TRUE(o.HasDebug("Calibration alert:"));
}

TEST(RefusedCalibrationPulse, IsSentAgainAtEveryPlaceInTheRun)
{
    SimMountConfig c = DriftingMount(6., 75.);
    c.decBacklashMs = 800.;
    const CalOutcome good = Calibrate<ExtractedRun>(c);
    const int pulses = good.Count(Event::Move);
    ASSERT_GT(pulses, 30);
    for (int failures : { 1, 2 })
        for (int at = 0; at < pulses; at++)
        {
            SCOPED_TRACE(std::to_string(failures) + " failed, pulse " + std::to_string(at));
            CalOutcome o = Calibrate<ExtractedRun>(c, Settings(),
                                                   [=](int frame, Settings&, SimMount& sim, ExtractedRun&)
                                                   {
                                                       if (frame == at)
                                                           sim.RefusePulses(failures);
                                                   });
            ExpectAccurate(o, c);
            const std::vector<Event> moves = o.Of(Event::Move);
            ASSERT_GT((int) moves.size(), at + failures);
            for (int i = 1; i <= failures; i++)
            {
                EXPECT_EQ(moves[(size_t) (at + i)].dir, moves[(size_t) at].dir);
                EXPECT_EQ(moves[(size_t) (at + i)].ms, moves[(size_t) at].ms);
            }
            // no step is logged for the failed ones
            EXPECT_EQ(CountDebug(o, "sending it again"), failures);
            EXPECT_EQ(o.measured.raStepCount, good.measured.raStepCount);
        }
}

TEST(RefusedCalibrationPulse, RefusalsThatGoOnEndTheCalibration)
{
    for (int from : { 0, 5, 14, 20, 30 }) // from each leg on
    {
        SCOPED_TRACE(from);
        SimMountConfig c = DriftingMount(0.);
        SimMount sim(c);
        CalOutcome o = RunCalibration<ExtractedRun>(sim, Settings(), 2000,
                                                    [=](int frame, Settings&, SimMount& m, ExtractedRun&)
                                                    {
                                                        if (frame == from)
                                                            m.RefusePulses(100000);
                                                    });
        EXPECT_EQ(o.outcome, Outcome::Failed);
        EXPECT_EQ(o.fail, Fail::PulsesFailed);
        EXPECT_EQ(sim.FailedPulses(), calibration_run::MAX_REFUSED_PULSES);
        EXPECT_EQ(o.Count(Event::Alert), 1);
        EXPECT_EQ(o.Count(Event::NotifyFailed), 1);
    }
}

TEST(RefusedCalibrationPulse, AGoodPulseStartsTheCountAgain)
{
    // all but one of the failures it takes, before every third good pulse
    SimMountConfig c = DriftingMount(0.);
    CalOutcome o = Calibrate<ExtractedRun>(c, Settings(),
                                           [](int frame, Settings&, SimMount& sim, ExtractedRun&)
                                           {
                                               if (frame % 12 == 0)
                                                   sim.RefusePulses(calibration_run::MAX_REFUSED_PULSES - 1);
                                           });
    ExpectAccurate(o, c);
}

namespace
{
// The calls whose reply never came, though the mount had the request
AlpacaErrors::CallError LostReply(long curlCode)
{
    AlpacaErrors::CallError e;
    e.kind = AlpacaErrors::CallError::Kind::Transport;
    e.curlCode = curlCode;
    return e;
}
} // namespace

TEST(CalibrationPulseWithALostReply, IsNotSentAgain)
{
    // the mount moved: a second pulse would move it twice for one step
    SimMountConfig c = DriftingMount(6., 75.);
    c.decBacklashMs = 800.;
    const CalOutcome good = Calibrate<ExtractedRun>(c);
    const int pulses = good.Count(Event::Move);
    for (long curlCode : { AlpacaErrors::kCurlOperationTimedOut, AlpacaErrors::kCurlGotNothing })
        for (int at = 0; at < pulses; at++)
        {
            SCOPED_TRACE("curl " + std::to_string(curlCode) + ", pulse " + std::to_string(at));
            CalOutcome o = Calibrate<ExtractedRun>(c, Settings(),
                                                   [=](int frame, Settings&, SimMount& sim, ExtractedRun&)
                                                   {
                                                       if (frame == at)
                                                           sim.FailPulses(1, LostReply(curlCode), true);
                                                   });
            ExpectAccurate(o, c);
            EXPECT_EQ(o.Count(Event::Move), pulses);
            EXPECT_EQ(CountDebug(o, "sending it again"), 0);
        }
}

TEST(CalibrationPulseWithALostReply, OnEveryPulseStillCalibrates)
{
    SimMountConfig c = DriftingMount(0.);
    SimMount sim(c);
    sim.FailPulses(100000, LostReply(AlpacaErrors::kCurlOperationTimedOut), true);
    CalOutcome o = RunCalibration<ExtractedRun>(sim, Settings(), 2000);
    ExpectAccurate(o, c);
    EXPECT_GT(sim.FailedPulses(), calibration_run::MAX_REFUSED_PULSES);
    EXPECT_EQ(CountDebug(o, "sending it again"), 0);
}
