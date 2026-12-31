// The frame rejection GuiderMultiStar::UpdateCurrentPosition runs after the primary star is found
// (#142): MassChecker (the star's mass against the median of the last frames) and DistanceChecker
// (the distance from the lock position against the smoothed guide error, with its 5 s wait and
// recovery), on an injected clock. Both moved unchanged from guider_multistar.cpp into
// src/frame_reject.cpp; test_multistar_parity.cpp compares them with the frozen copy of the old
// code. These pin what they do, and that a recovery no longer keeps the forced tolerance (#261,
// RecoveringToGuidingClearsTheForcedTolerance).

#include <gtest/gtest.h>

#include "frame_reject.h"
#include "star/synthetic_star.h"
#include "star_find_core.h"

#include <algorithm>
#include <cmath>
#include <random>
#include <string>
#include <vector>

using frame_reject::BrighterStarCheck;
using frame_reject::DistanceChecker;
using frame_reject::GuiderStatus;
using frame_reject::MassChecker;

namespace
{
constexpr int64_t kT0 = 100000; // an arbitrary monotonic reading
constexpr int64_t kFrameMs = 2000; // 2 s frames

// Appends n frames of mass at kFrameMs intervals from *t
void Feed(MassChecker& mc, double mass, int n, int64_t *t)
{
    for (int i = 0; i < n; i++)
    {
        mc.AppendData(mass, *t);
        *t += kFrameMs;
    }
}

GuiderStatus Guiding(double avgDist = 1.0, unsigned int frames = 20)
{
    GuiderStatus g;
    g.guiding = true;
    g.frameCount = frames;
    g.avgDist = avgDist;
    return g;
}

constexpr double kNoJumpTolerance = 9e99; // UpdateCurrentPosition's tolerance with tolerate-jumps off
} // namespace

// --- MassChecker ---

TEST(MassChecker, NeverRejectsWithFewerThanFiveEntries)
{
    MassChecker mc;
    int64_t t = kT0;
    Feed(mc, 1000, 4, &t);
    double limits[4] = {};
    EXPECT_FALSE(mc.CheckMass(1e9, 0.5, limits));
    EXPECT_FALSE(mc.CheckMass(0, 0.5, limits));
    Feed(mc, 1000, 1, &t);
    EXPECT_TRUE(mc.CheckMass(1e9, 0.5, limits));
}

TEST(MassChecker, SteadyMassLimits)
{
    // Steady 1000 at threshold 0.5: low 1000 * 0.5, median, high 1000 * 1.5, median * (1 + 2 * 0.5)
    MassChecker mc;
    int64_t t = kT0;
    Feed(mc, 1000, 20, &t);
    double limits[4] = {};
    EXPECT_FALSE(mc.CheckMass(1400, 0.5, limits));
    EXPECT_DOUBLE_EQ(limits[0], 500);
    EXPECT_DOUBLE_EQ(limits[1], 1000);
    EXPECT_DOUBLE_EQ(limits[2], 1500);
    EXPECT_DOUBLE_EQ(limits[3], 2000);
    EXPECT_TRUE(mc.CheckMass(1600, 0.5, limits)); // over limits[2]
    EXPECT_TRUE(mc.CheckMass(499, 0.5, limits)); // under limits[0]
    EXPECT_FALSE(mc.CheckMass(501, 0.5, limits));
    EXPECT_FALSE(mc.CheckMass(1500, 0.5, limits)); // the limits are exclusive
    EXPECT_FALSE(mc.CheckMass(500, 0.5, limits));
}

TEST(MassChecker, HighWaterMarkTracksTheMedianNotOneSample)
{
    // A single bright frame does not move the median, so it does not raise the high limit
    MassChecker mc;
    int64_t t = kT0;
    Feed(mc, 1000, 10, &t);
    Feed(mc, 3000, 1, &t);
    Feed(mc, 1000, 10, &t);
    double limits[4] = {};
    EXPECT_TRUE(mc.CheckMass(1600, 0.5, limits));
    EXPECT_DOUBLE_EQ(limits[2], 1500);
    EXPECT_DOUBLE_EQ(mc.HighMass(), 1000);
}

TEST(MassChecker, MedianSpikeLimitWhenDimmed)
{
    // After the median rose to 2000 and fell back to 1000 (clouds), the high-water limit is
    // 3000, but a spike over the median * 2 is still rejected
    MassChecker mc;
    int64_t t = kT0;
    double limits[4] = {};
    Feed(mc, 2000, 20, &t);
    mc.CheckMass(2000, 0.5, limits);
    t += 2 * MassChecker::DefaultTimeWindowMs; // the 2000s age out
    Feed(mc, 1000, 20, &t);
    EXPECT_TRUE(mc.CheckMass(2100, 0.5, limits));
    EXPECT_DOUBLE_EQ(limits[2], 3000);
    EXPECT_DOUBLE_EQ(limits[3], 2000);
    EXPECT_FALSE(mc.CheckMass(1900, 0.5, limits));
}

TEST(MassChecker, LowWaterMarkDriftsBackUpFivePercentPerCheck)
{
    MassChecker mc;
    int64_t t = kT0;
    double limits[4] = {};
    Feed(mc, 400, 20, &t);
    mc.CheckMass(400, 0.5, limits);
    EXPECT_DOUBLE_EQ(mc.LowMass(), 400);
    t += 2 * MassChecker::DefaultTimeWindowMs;
    Feed(mc, 1000, 20, &t);
    mc.CheckMass(1000, 0.5, limits);
    EXPECT_DOUBLE_EQ(mc.LowMass(), 400 + 0.05 * 600);
    mc.CheckMass(1000, 0.5, limits);
    EXPECT_DOUBLE_EQ(mc.LowMass(), 430 + 0.05 * 570);
}

TEST(MassChecker, SustainedCloudFadeRejectionRun)
{
    // A drop to 40 % at 2 s frames, every frame appended as UpdateCurrentPosition does (a
    // rejected mass is appended too). The frames are rejected until the median follows the drop:
    // with a 45 s window of 22 frames, after 12 frames.
    MassChecker mc;
    int64_t t = kT0;
    double limits[4] = {};
    Feed(mc, 1000, 30, &t);
    int rejected = 0;
    for (int i = 0; i < 40; i++)
    {
        bool reject = mc.CheckMass(400, 0.5, limits);
        mc.AppendData(400, t);
        t += kFrameMs;
        if (!reject)
            break;
        ++rejected;
    }
    EXPECT_EQ(rejected, 12);
}

TEST(MassChecker, SlowFadeUnderTheThresholdIsAccepted)
{
    // A 50 % fade over 100 frames never trips threshold 0.5
    MassChecker mc;
    int64_t t = kT0;
    Feed(mc, 1000, 20, &t);
    double limits[4] = {};
    for (int i = 0; i <= 100; i++)
    {
        double mass = 1000 - 5 * i;
        EXPECT_FALSE(mc.CheckMass(mass, 0.5, limits)) << i;
        mc.AppendData(mass, t);
        t += kFrameMs;
    }
}

TEST(MassChecker, ManualExposureChangeResets)
{
    MassChecker mc;
    mc.SetExposure(1000, false);
    int64_t t = kT0;
    Feed(mc, 1000, 10, &t);
    mc.SetExposure(1000, false);
    EXPECT_EQ(mc.Count(), 10u);
    mc.SetExposure(2000, false);
    EXPECT_EQ(mc.Count(), 0u);
}

TEST(MassChecker, AutoExposureNormalisesAndDoesNotReset)
{
    MassChecker mc;
    mc.SetExposure(1000, true); // auto on: a reset
    int64_t t = kT0;
    Feed(mc, 1000, 10, &t); // 1 per ms
    mc.SetExposure(2000, true);
    EXPECT_EQ(mc.Count(), 10u);
    EXPECT_DOUBLE_EQ(mc.AdjustedMass(2000), 1.0);
    double limits[4] = {};
    EXPECT_FALSE(mc.CheckMass(2000, 0.5, limits)); // the same flux at twice the exposure
    EXPECT_DOUBLE_EQ(limits[1], 1.0); // not rejected: limits stay per ms
    EXPECT_TRUE(mc.CheckMass(3200, 0.5, limits)); // 1.6 per ms
    // rejected: multiplied back by the exposure for the log
    EXPECT_DOUBLE_EQ(limits[0], 1000);
    EXPECT_DOUBLE_EQ(limits[1], 2000);
    EXPECT_DOUBLE_EQ(limits[2], 3000);
    EXPECT_DOUBLE_EQ(limits[3], 4000);
    mc.SetExposure(2000, false); // auto off: a reset
    EXPECT_EQ(mc.Count(), 0u);
}

TEST(MassChecker, EntriesOlderThanTwiceTheWindowAreDropped)
{
    MassChecker mc;
    const int64_t kept = 2 * MassChecker::DefaultTimeWindowMs; // 45 s
    mc.AppendData(1000, kT0);
    mc.AppendData(1000, kT0 + kept);
    EXPECT_EQ(mc.Count(), 2u); // exactly the window old: kept
    mc.AppendData(1000, kT0 + kept + 1);
    EXPECT_EQ(mc.Count(), 2u); // the first one dropped
    mc.SetTimeWindow(1000);
    mc.AppendData(1000, kT0 + kept + 2002);
    EXPECT_EQ(mc.Count(), 1u);
}

TEST(MassChecker, ZeroThresholdRejectsNearlyEveryFrameOfANoisySteadySeries)
{
    // Threshold 0 makes the spike limit the median itself, so every mass over the median is
    // rejected, and the low limit, the lowest median seen drifting back up, rejects most of the
    // rest: with 3 % noise, over 90 % of the frames of a steady star
    MassChecker mc;
    std::mt19937 rng(1);
    std::normal_distribution<double> noise(1000, 30);
    int64_t t = kT0;
    double limits[4] = {};
    int rejected = 0;
    const int n = 400;
    for (int i = 0; i < n + 10; i++)
    {
        double mass = noise(rng);
        if (i >= 10 && mc.CheckMass(mass, 0., limits))
            ++rejected;
        mc.AppendData(mass, t);
        t += kFrameMs;
    }
    EXPECT_GT(rejected, n * 9 / 10);
}

TEST(MassChecker, ResetForgetsTheMarks)
{
    MassChecker mc;
    int64_t t = kT0;
    Feed(mc, 1000, 10, &t);
    double limits[4] = {};
    mc.CheckMass(1000, 0.5, limits);
    mc.Reset();
    EXPECT_EQ(mc.Count(), 0u);
    EXPECT_DOUBLE_EQ(mc.HighMass(), 0.);
    EXPECT_DOUBLE_EQ(mc.LowMass(), 9e99);
}

// --- BrighterStarCheck (#342): on top of MassChecker, as GuiderMultiStar::UpdateCurrentPosition uses it ---

namespace
{
// Frames of one star, 2 s apart. rejected is what the guider drops, byMass what CheckMass alone would drop
struct StarRun
{
    MassChecker mc;
    BrighterStarCheck check;
    int64_t t = kT0;
    int rejected = 0;
    int byMass = 0;

    bool Frame(double mass, double moved)
    {
        double limits[4] = {};
        bool const mass_ = mc.CheckMass(mass, 0.5, limits);
        bool const same = check.IsGuideStar(mass_, mass, limits, moved); // for every frame
        bool const drop = mass_ && !same;
        byMass += mass_;
        rejected += drop;
        mc.AppendData(mass, t);
        t += kFrameMs;
        return !drop;
    }
    void Frames(int n, double mass, double moved)
    {
        for (int i = 0; i < n; i++)
            Frame(mass, moved);
    }
    void NoStar(int n)
    {
        t += n * kFrameMs;
        check.Reset();
    }
    void Count() { rejected = byMass = 0; }
};
} // namespace

TEST(BrighterStarCheck, TheGuideStarIsNotLostWhenCloudClears)
{
    StarRun run;
    run.Frames(20, 1000, 0.3);
    run.Frames(30, 200, 0.3); // thin cloud, for longer than the median lasts
    run.NoStar(5);
    run.Count();
    run.Frames(20, 1000, 0.3);
    EXPECT_EQ(run.rejected, 0);
    EXPECT_EQ(run.byMass, 9); // the fault: 18 s of a clear star reported as lost
}

TEST(BrighterStarCheck, SlowClearing)
{
    StarRun run;
    run.Frames(20, 1000, 0.3);
    run.Frames(30, 200, 0.3);
    run.Count();
    for (int i = 0; i <= 30; i++)
        run.Frame(200 + 800 * i / 30.0, 0.3);
    run.Frames(20, 1000, 0.3);
    EXPECT_EQ(run.rejected, 0);
    EXPECT_GT(run.byMass, 5);
}

TEST(BrighterStarCheck, GuidingStartedInCloud)
{
    // brighter than it has been at all: one frame is dropped, the next is the same star again
    StarRun run;
    run.Frames(30, 200, 0.3);
    run.Count();
    run.Frames(20, 1000, 0.3);
    EXPECT_EQ(run.rejected, 1);
    EXPECT_GT(run.byMass, 5);
}

TEST(BrighterStarCheck, AnotherStarIsStillRejected)
{
    for (double moved : { 3.01, 4.1, 13.0 })
    {
        StarRun afterCloud;
        afterCloud.Frames(20, 1000, 0.3);
        afterCloud.Frames(30, 200, 0.3);
        afterCloud.NoStar(5);
        afterCloud.Count();
        afterCloud.Frames(20, 1000, moved);
        EXPECT_EQ(afterCloud.rejected, afterCloud.byMass) << moved;
        EXPECT_EQ(afterCloud.rejected, 9) << moved;

        StarRun clear;
        clear.Frames(20, 1000, 0.3);
        clear.Count();
        clear.Frames(20, 2000, moved);
        EXPECT_EQ(clear.rejected, clear.byMass) << moved;
        EXPECT_GT(clear.rejected, 5) << moved;
    }
}

TEST(BrighterStarCheck, AFlashOfOneFrameInAClearSkyIsStillRejected)
{
    StarRun run;
    run.Frames(20, 1000, 0.3);
    for (int i = 0; i < 5; i++)
    {
        EXPECT_FALSE(run.Frame(3000, 2.5));
        EXPECT_TRUE(run.Frame(1000, 0.3));
        EXPECT_TRUE(run.Frame(1000, 0.3));
    }
}

TEST(BrighterStarCheck, AFlashIsStillRejectedAfterOneBeforeFramesWithoutAStar)
{
    StarRun run;
    run.Frames(20, 1000, 0.3);
    EXPECT_FALSE(run.Frame(3000, 2.5));
    run.NoStar(3);
    EXPECT_FALSE(run.Frame(3000, 2.5));
    EXPECT_TRUE(run.Frame(1000, 0.3));
}

TEST(BrighterStarCheck, ADimmerStarIsStillRejected)
{
    StarRun run;
    run.Frames(20, 1000, 0.3);
    run.Count();
    run.Frames(20, 400, 0.2);
    EXPECT_EQ(run.rejected, run.byMass);
    EXPECT_GT(run.rejected, 5);
}

TEST(BrighterStarCheck, Limits)
{
    double const limits[4] = { 100, 200, 1500, 400 };
    BrighterStarCheck c;
    EXPECT_FALSE(c.IsGuideStar(false, 1000, limits, 0.3)); // nothing was rejected
    EXPECT_TRUE(c.IsGuideStar(true, 1000, limits, 3.0));
    EXPECT_FALSE(c.IsGuideStar(true, 1000, limits, 3.01));
    EXPECT_FALSE(c.IsGuideStar(true, 200, limits, 0.3)); // the median itself is not brighter
    // over the high limit only after a frame that was brighter too, and Reset forgets that frame
    EXPECT_FALSE(c.IsGuideStar(true, 1501, limits, 0.3));
    EXPECT_TRUE(c.IsGuideStar(true, 1501, limits, 0.3));
    c.Reset();
    EXPECT_FALSE(c.IsGuideStar(true, 1501, limits, 0.3));
}

TEST(BrighterStarCheck, WithAutoExposureTheLimitsAreMasses)
{
    // CheckMass compares mass / exposure and hands the limits back as masses
    MassChecker mc;
    mc.SetExposure(1000, true);
    int64_t t = kT0;
    double limits[4] = {};
    Feed(mc, 1000, 20, &t);
    ASSERT_FALSE(mc.CheckMass(1000, 0.5, limits)); // it has seen the clear star
    Feed(mc, 200, 20, &t);
    mc.SetExposure(4000, true);
    ASSERT_TRUE(mc.CheckMass(4000, 0.5, limits));
    EXPECT_TRUE(BrighterStarCheck().IsGuideStar(true, 4000, limits, 0.3));
}

TEST(BrighterStarCheck, ABrighterNeighbourIsFoundFurtherAwayThanTheLimit)
{
    // The real star finder on a guide star with a brighter one beside it. The field moves until the neighbour comes into
    // the search region. When that makes the found star over 1.5 times brighter, which CheckMass rejects, it is
    // further from the last position than the limit. At the smallest region (7 px) that holds for a field that moves up
    // to 3 px between two frames; a jump of 5.5 px can bring a neighbour from 9 px away to within the limit there
    constexpr int SIZE = 120;
    double nearest = 1e9;
    int taken = 0;
    for (int region : { 7, 10, 15 })
        for (double sigma : { 1.0, 1.5, 2.5, 4.0 })
            for (double ratio : { 1.2, 1.5, 3.0, 10.0, 30.0 })
                for (double distance = region - 1.0; distance <= region + 10.0; distance += 0.5)
                {
                    auto find = [&](double shift)
                    {
                        synth::Frame f(SIZE, SIZE, 800.0);
                        synth::AddStar(f, 60.0 - shift, 60.0, sigma, 20000.0);
                        synth::AddStar(f, 60.0 - shift + distance, 60.0, sigma, 20000.0 * ratio);
                        std::vector<unsigned short> const px = synth::Quantize(f);
                        star_find::StarImage im;
                        im.data = px.data();
                        im.width = im.height = SIZE;
                        return star_find::FindStar(im, 60, 60, region, star_find::Mode::Centroid, 0.0, 99.0, 0);
                    };
                    star_find::Output const before = find(0.0);
                    if (!before.found || std::fabs(before.x - 60.0) > 1.0)
                        continue; // the neighbour is found from the start: it is the guide star
                    for (double shift = 0.25; shift <= (region < 15 ? 3.0 : 6.0); shift += 0.25)
                    {
                        star_find::Output const o = find(shift);
                        if (!o.found || o.mass <= 1.5 * before.mass)
                            continue;
                        ++taken;
                        nearest = std::min(nearest, std::hypot(o.x - before.x, o.y - before.y));
                    }
                }
    EXPECT_GT(taken, 100);
    EXPECT_GT(nearest, frame_reject::SAME_STAR_MAX_PX);
    RecordProperty("nearest_milli_px", static_cast<int>(1000 * nearest));
    RecordProperty("taken", taken);
}

// --- DistanceChecker ---

TEST(DistanceChecker, AcceptsWhileNotGuidingPausedSettlingOrWithoutStats)
{
    DistanceChecker dc;
    GuiderStatus g = Guiding();
    g.guiding = false;
    EXPECT_TRUE(dc.CheckDistance(1e6, 4, g, kT0));
    g = Guiding();
    g.paused = true;
    EXPECT_TRUE(dc.CheckDistance(1e6, 4, g, kT0));
    g = Guiding();
    g.settling = true;
    EXPECT_TRUE(dc.CheckDistance(1e6, 4, g, kT0));
    g = Guiding(1.0, DistanceChecker::MIN_FRAMES_FOR_STATS - 1);
    EXPECT_TRUE(dc.CheckDistance(1e6, 4, g, kT0));
    EXPECT_EQ(dc.GetState(), DistanceChecker::ST_GUIDING);
    g = Guiding(1.0, DistanceChecker::MIN_FRAMES_FOR_STATS);
    EXPECT_FALSE(dc.CheckDistance(1e6, 4, g, kT0));
}

TEST(DistanceChecker, JumpWaitRecoverCycle)
{
    std::vector<std::string> log;
    DistanceChecker dc([&log](const std::string& s) { log.push_back(s); });
    GuiderStatus g = Guiding(1.0);
    EXPECT_TRUE(dc.CheckDistance(4.0, 4, g, kT0)); // not over tolerance * avgDist
    EXPECT_FALSE(dc.CheckDistance(4.1, 4, g, kT0));
    EXPECT_EQ(dc.GetState(), DistanceChecker::ST_WAITING);
    EXPECT_DOUBLE_EQ(dc.ForceTolerance(), 0.); // a jump does not force the tolerance
    EXPECT_FALSE(dc.CheckDistance(10, 4, g, kT0 + 4999));
    EXPECT_TRUE(dc.CheckDistance(10, 4, g, kT0 + DistanceChecker::WAIT_INTERVAL_MS));
    EXPECT_EQ(dc.GetState(), DistanceChecker::ST_RECOVERING);
    EXPECT_TRUE(dc.CheckDistance(10, 4, g, kT0 + 6000)); // recovering accepts the large ones
    EXPECT_TRUE(dc.CheckDistance(1, 4, g, kT0 + 8000));
    EXPECT_EQ(dc.GetState(), DistanceChecker::ST_GUIDING);
    std::vector<std::string> want = {
        "DistanceChecker: reject for large offset (4.10 > 4.00) avgDist = 1.00 count = 20\n",
        "DistanceChecker: activated\n",
        "DistanceChecker: reject for large offset (10.00 > 4.00) avgDist = 1.00 count = 20\n",
        "DistanceChecker: reject for large offset (10.00 > 4.00) avgDist = 1.00 count = 20\n",
        "DistanceChecker: begin recovering\n",
        "DistanceChecker: reject for large offset (10.00 > 4.00) avgDist = 1.00 count = 20\n",
        "DistanceChecker: deactivated\n",
    };
    EXPECT_EQ(log, want);
}

TEST(DistanceChecker, SmallOffsetWhileWaitingEndsTheWait)
{
    DistanceChecker dc;
    GuiderStatus g = Guiding(1.0);
    EXPECT_FALSE(dc.CheckDistance(5, 4, g, kT0));
    EXPECT_TRUE(dc.CheckDistance(1, 4, g, kT0 + 1000));
    EXPECT_EQ(dc.GetState(), DistanceChecker::ST_GUIDING);
    EXPECT_FALSE(dc.CheckDistance(5, 4, g, kT0 + 2000)); // a new jump waits again
}

TEST(DistanceChecker, ActivateForcesToleranceTwoUntilASmallOffset)
{
    // A lost star or a mass change: the next frames over 2x the average are rejected even with
    // tolerate-jumps off, for up to 5 s
    DistanceChecker dc;
    GuiderStatus g = Guiding(1.0);
    dc.Activate(kT0);
    EXPECT_EQ(dc.GetState(), DistanceChecker::ST_WAITING);
    EXPECT_DOUBLE_EQ(dc.ForceTolerance(), 2.0);
    EXPECT_FALSE(dc.CheckDistance(2.5, kNoJumpTolerance, g, kT0 + 2000));
    EXPECT_TRUE(dc.CheckDistance(1.5, kNoJumpTolerance, g, kT0 + 4000));
    EXPECT_EQ(dc.GetState(), DistanceChecker::ST_GUIDING);
    EXPECT_DOUBLE_EQ(dc.ForceTolerance(), 0.);
    EXPECT_TRUE(dc.CheckDistance(2.5, kNoJumpTolerance, g, kT0 + 6000));
}

TEST(DistanceChecker, ActivateOnlyFromGuiding)
{
    // A second Activate while waiting does not restart the 5 s
    DistanceChecker dc;
    GuiderStatus g = Guiding(1.0);
    dc.Activate(kT0);
    dc.Activate(kT0 + 4000);
    EXPECT_TRUE(dc.CheckDistance(10, kNoJumpTolerance, g, kT0 + DistanceChecker::WAIT_INTERVAL_MS));
    EXPECT_EQ(dc.GetState(), DistanceChecker::ST_RECOVERING);
}

TEST(DistanceChecker, RecoveringToGuidingClearsTheForcedTolerance)
{
    // #261: Activate (a lost star) forces the tolerance to 2.0, and ST_WAITING -> ST_RECOVERING
    // -> ST_GUIDING now clears it as ST_WAITING -> ST_GUIDING does. It used to stay, so back to
    // guiding with tolerate-jumps off (9e99) the next frame over 2x the smoothed error was still
    // rejected as a jump ("Recovering", a StarLost to the client and an unguided frame), and so
    // were the frames after it for up to 5 s. Upstream PHD2 has the bug.
    DistanceChecker dc;
    GuiderStatus g = Guiding(1.0);
    dc.Activate(kT0);
    EXPECT_FALSE(dc.CheckDistance(3, kNoJumpTolerance, g, kT0 + 2000));
    EXPECT_TRUE(dc.CheckDistance(3, kNoJumpTolerance, g, kT0 + DistanceChecker::WAIT_INTERVAL_MS));
    EXPECT_EQ(dc.GetState(), DistanceChecker::ST_RECOVERING);
    // still small at the forced 2.0 while recovering
    EXPECT_TRUE(dc.CheckDistance(2.5, kNoJumpTolerance, g, kT0 + 6000));
    EXPECT_EQ(dc.GetState(), DistanceChecker::ST_RECOVERING);
    EXPECT_TRUE(dc.CheckDistance(1, kNoJumpTolerance, g, kT0 + 7000));
    EXPECT_EQ(dc.GetState(), DistanceChecker::ST_GUIDING);
    EXPECT_DOUBLE_EQ(dc.ForceTolerance(), 0.);
    EXPECT_TRUE(dc.CheckDistance(2.5, kNoJumpTolerance, g, kT0 + 9000));
    EXPECT_TRUE(dc.CheckDistance(1e6, kNoJumpTolerance, g, kT0 + 11000));
    EXPECT_EQ(dc.GetState(), DistanceChecker::ST_GUIDING);
}

TEST(DistanceChecker, AfterARecoveryTheCallersToleranceApplies)
{
    // #261: with tolerate-jumps on at 4, a recovery leaves 4 in force, not 2
    DistanceChecker dc;
    GuiderStatus g = Guiding(1.0);
    dc.Activate(kT0);
    EXPECT_TRUE(dc.CheckDistance(3, 4, g, kT0 + DistanceChecker::WAIT_INTERVAL_MS));
    EXPECT_TRUE(dc.CheckDistance(1, 4, g, kT0 + 7000));
    EXPECT_TRUE(dc.CheckDistance(3.9, 4, g, kT0 + 9000));
    EXPECT_FALSE(dc.CheckDistance(4.1, 4, g, kT0 + 11000));
    EXPECT_EQ(dc.GetState(), DistanceChecker::ST_WAITING);
}
