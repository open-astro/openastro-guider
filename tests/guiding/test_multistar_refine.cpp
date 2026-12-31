// The multi-star refine step (#142, #343): multistar_refine::Refine, which GuiderMultiStar::RefineOffset
// delegates to, on plain star records and a scripted star finder. The MultistarRefine tests pin its rules,
// and that the star after a zero-count drop is counted once (#262, ZeroCountDropCountsTheNextStarOnce).
// The MultistarTruth tests move a simulated field by a known amount and compare the result with it, not with
// what PHD2 gives, which reports about half of a small lasting shift.

#include <gtest/gtest.h>

#include "multistar_refine.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <random>
#include <string>
#include <vector>

namespace
{
struct Point
{
    double X = 0.;
    double Y = 0.;
};

// The GuideStar fields Refine reads and writes
struct TestStar
{
    int id = 0;
    double X = 0.;
    double Y = 0.;
    double SNR = 10.;
    Point referencePoint;
    Point referenceOffset;
    unsigned int referenceFrames = multistar_refine::REFERENCE_FRAMES;
    unsigned int missCount = 0;
    unsigned int zeroCount = 0;
    Point offsetFromPrimary;
    bool wasLost = false;
    StarNoise noise;
};

struct FindCall
{
    int id;
    double x;
    double y;
    bool verbose;
};

// Where each star is found on this frame (by id), or not found when absent
struct Sky
{
    std::map<int, Point> found;
    std::vector<FindCall> calls;

    bool operator()(TestStar& s, double x, double y, bool verbose)
    {
        calls.push_back({ s.id, x, y, verbose });
        auto it = found.find(s.id);
        if (it == found.end())
            return false;
        s.X = it->second.X;
        s.Y = it->second.Y;
        return true;
    }

    int CallsFor(int id) const
    {
        int n = 0;
        for (const FindCall& c : calls)
            n += c.id == id;
        return n;
    }
};

struct Fixture
{
    std::vector<TestStar> stars;
    multistar_refine::Frame frame;
    multistar_refine::State state;
    DescriptiveStats stats;
    Sky sky;
    std::vector<std::string> log;
    bool validPositions = true;

    Fixture()
    {
        TestStar primary;
        primary.X = 500;
        primary.Y = 400;
        stars.push_back(primary);
        frame.primaryX = 500;
        frame.primaryY = 400;
        frame.primarySNR = 10;
        frame.maxStars = 9;
        frame.stabilitySigmaX = 5;
        // Five primary distances (sigma 1.10) so the sixth, this frame's, ends the start-up
        // stabilisation; a primary distance of 1-2 px keeps sigma about 1
        for (double d : { 0., 2., 0., 2., 0. })
            stats.AddValue(d);
    }

    // A secondary at (x, y) whose reference point is there too
    TestStar& AddStar(int id, double x, double y, double snr = 10.)
    {
        TestStar s;
        s.id = id;
        s.X = s.referencePoint.X = x;
        s.Y = s.referencePoint.Y = y;
        s.SNR = snr;
        s.offsetFromPrimary = { x - frame.primaryX, y - frame.primaryY };
        stars.push_back(s);
        return stars.back();
    }

    // The star with this id is found moved by (dx, dy) from its reference point
    void Move(int id, double dx, double dy)
    {
        for (const TestStar& s : stars)
            if (s.id == id)
                sky.found[id] = { s.referencePoint.X + dx, s.referencePoint.Y + dy };
    }

    multistar_refine::Result Run(double offsetX, double offsetY)
    {
        frame.offsetX = offsetX;
        frame.offsetY = offsetY;
        bool valid = validPositions;
        return multistar_refine::Refine(
            stars, frame, state, stats, [this](TestStar& s, double x, double y, bool v) { return sky(s, x, y, v); },
            [valid](double, double) { return valid; }, [this](const std::string& s) { log.push_back(s); });
    }

    const TestStar *Find(int id) const
    {
        for (const TestStar& s : stars)
            if (s.id == id)
                return &s;
        return nullptr;
    }
};
} // namespace

TEST(MultistarRefine, SnrWeightedMeanOfTheField)
{
    Fixture f;
    f.AddStar(1, 100, 100, 10); // weight 1
    f.AddStar(2, 200, 100, 20); // weight 2
    f.AddStar(3, 300, 100, 5); // weight 0.5
    f.Move(1, 1.0, 0.);
    f.Move(2, 1.2, 0.);
    f.Move(3, 1.3, 0.);
    multistar_refine::Result r = f.Run(1.4, 0.);
    ASSERT_TRUE(r.refined);
    EXPECT_NEAR(r.offsetX, (1.4 + 1 * 1.0 + 2 * 1.2 + 0.5 * 1.3) / (1 + 1 + 2 + 0.5), 1e-12);
    EXPECT_DOUBLE_EQ(r.offsetY, 0.);
    EXPECT_EQ(r.starsUsed, 4u);
    ASSERT_EQ(f.log.size(), 2u);
    EXPECT_EQ(f.log[0], "MultiStar: [#1 1.00,0.00,1.00,U] [#2 1.20,0.00,2.00,U] [#3 1.30,0.00,0.50,U] \n");
    EXPECT_EQ(f.log[1], "refined, 3 included, MultiStar: {1.21, 0.00}, one-star: {1.40, 0.00}\n");
    // looked for where last found, minimal logging
    ASSERT_EQ(f.sky.calls.size(), 3u);
    EXPECT_EQ(f.sky.calls[0].x, 100);
    EXPECT_FALSE(f.sky.calls[0].verbose);
}

TEST(MultistarRefine, MeanAppliedWhenLargerToo)
{
    Fixture f;
    f.AddStar(1, 100, 100);
    f.Move(1, 1.5, 0.);
    multistar_refine::Result r = f.Run(1.0, 0.);
    EXPECT_TRUE(r.refined);
    EXPECT_DOUBLE_EQ(r.offsetX, 1.25);
    EXPECT_EQ(r.starsUsed, 2u);
    EXPECT_EQ(f.log.back(), "refined, 1 included, MultiStar: {1.25, 0.00}, one-star: {1.00, 0.00}\n");
}

TEST(MultistarRefine, NoPrimaryOffsetNoRefinement)
{
    Fixture f;
    f.AddStar(1, 100, 100);
    f.Move(1, 1.0, 0.);
    multistar_refine::Result r = f.Run(0., 0.);
    EXPECT_FALSE(r.refined);
    EXPECT_TRUE(f.sky.calls.empty());
    EXPECT_TRUE(f.log.empty());
}

TEST(MultistarRefine, StabilisesUntilSixPrimaryDistances)
{
    Fixture f;
    f.stats.ClearAll();
    f.AddStar(1, 100, 100);
    f.Move(1, 1.0, 0.);
    for (int i = 0; i < 5; i++)
    {
        EXPECT_FALSE(f.Run(1.0, 0.).refined);
        EXPECT_TRUE(f.state.stabilizing);
    }
    EXPECT_TRUE(f.sky.calls.empty());
}

TEST(MultistarRefine, LargePrimaryJumpStabilisesUntilBackWithinTwoSigma)
{
    Fixture f;
    f.AddStar(1, 100, 100);
    f.Move(1, 0.5, 0.);
    // The frame's own distance is in the sigma, so a steady history makes a jump stand out
    f.stats.ClearAll();
    for (int i = 0; i < 40; i++)
        f.stats.AddValue(i % 2 ? 1.2 : 0.8);
    multistar_refine::Result r = f.Run(3.0, 0.); // sigma 0.37 with it: over 5 sigma
    EXPECT_FALSE(r.refined);
    EXPECT_TRUE(f.state.stabilizing);
    EXPECT_EQ(f.log.front(), "MultiStar: large primary error, entering stabilization period\n");
    EXPECT_TRUE(f.sky.calls.empty());
    // sigma 0.37: 1.0 is over 2 sigma, still stabilising
    EXPECT_FALSE(f.Run(1.0, 0.).refined);
    EXPECT_TRUE(f.state.stabilizing);
    // 0.6 is within 2 sigma: the stabilisation ends and the same frame is refined
    r = f.Run(0.6, 0.);
    EXPECT_FALSE(f.state.stabilizing);
    EXPECT_TRUE(r.refined);
    EXPECT_DOUBLE_EQ(r.offsetX, (0.6 + 0.5) / 2);
}

TEST(MultistarRefine, ZeroMovementOnBothAxesDropsTheStar)
{
    Fixture f;
    f.AddStar(1, 100, 100);
    f.AddStar(2, 200, 100);
    f.Move(1, 0., 0.);
    f.Move(2, 1.0, 0.);
    multistar_refine::Result r = f.Run(1.4, 0.);
    EXPECT_EQ(f.Find(1), nullptr);
    EXPECT_EQ(f.sky.CallsFor(2), 1);
    EXPECT_EQ(r.starsUsed, 3u); // the dropped star is counted
    EXPECT_DOUBLE_EQ(r.offsetX, (1.4 + 1.0) / 2);
    EXPECT_EQ(f.log[0], "MultiStar: [#1 0.00,0.00,0.00,DZ] [#1 1.00,0.00,1.00,U] \n");
}

TEST(MultistarRefine, ZeroCountDropCountsTheNextStarOnce)
{
    // #262: a star whose movement is exactly zero on one axis five frames running is dropped, and
    // the next star is found and averaged once. The drop's continue used to leave the erasures
    // flag set, so the next star's pass did not advance past it and it was found and averaged a
    // second time: twice its weight, and starsUsed counted it twice. Upstream PHD2 has the bug.
    Fixture f;
    TestStar& a = f.AddStar(1, 100, 100);
    a.zeroCount = 4;
    f.AddStar(2, 200, 100);
    f.AddStar(3, 300, 100);
    f.Move(1, 0., 0.5); // zero on X: zeroCount 5
    f.Move(2, 1.0, 0.);
    f.Move(3, 1.2, 0.);
    multistar_refine::Result r = f.Run(1.4, 0.);
    EXPECT_EQ(f.Find(1), nullptr);
    EXPECT_EQ(f.sky.CallsFor(2), 1);
    EXPECT_EQ(f.sky.CallsFor(3), 1);
    EXPECT_EQ(r.starsUsed, 4u); // 1 + the dropped star 1 + star 2 + star 3
    EXPECT_NEAR(r.offsetX, (1.4 + 1.0 + 1.2) / 3, 1e-12);
    EXPECT_EQ(f.log[0], "MultiStar: [#1 0.00,0.00,0.00,DZ] [#1 1.00,0.00,1.00,U] [#2 1.20,0.00,1.00,U] \n");
    EXPECT_EQ(f.log[1], "refined, 2 included, MultiStar: {1.20, 0.00}, one-star: {1.40, 0.00}\n");
}

TEST(MultistarRefine, ZeroCountDropBeforeAMissCountsEveryStarOnce)
{
    // #262: when the star after the drop is a miss, the star after it used to be the one counted
    // twice, the miss's own continue passing the flag on
    Fixture f;
    TestStar& a = f.AddStar(1, 100, 100);
    a.zeroCount = 4;
    f.AddStar(2, 200, 100);
    f.AddStar(3, 300, 100);
    f.Move(1, 0., 0.5);
    f.Move(2, 20., 0.); // far from the median: a miss
    f.Move(3, 1.0, 0.);
    multistar_refine::Result r = f.Run(1.4, 0.);
    EXPECT_EQ(f.sky.CallsFor(2), 1);
    EXPECT_EQ(f.sky.CallsFor(3), 1);
    EXPECT_EQ(r.starsUsed, 4u);
    EXPECT_DOUBLE_EQ(r.offsetX, (1.4 + 1.0) / 2);
}

TEST(MultistarRefine, ZeroCountDropOfTheLastStar)
{
    Fixture f;
    f.AddStar(1, 100, 100);
    TestStar& b = f.AddStar(2, 200, 100);
    b.zeroCount = 4;
    f.Move(1, 1.0, 0.5);
    f.Move(2, 0.5, 0.);
    multistar_refine::Result r = f.Run(1.4, 0.5);
    EXPECT_EQ(f.stars.size(), 2u);
    EXPECT_EQ(f.Find(2), nullptr);
    EXPECT_EQ(r.starsUsed, 3u);
    EXPECT_DOUBLE_EQ(r.offsetX, (1.4 + 1.0) / 2);
}

TEST(MultistarRefine, OneAxisZeroCountsUpAndDecaysOnMovement)
{
    Fixture f;
    f.AddStar(1, 100, 100);
    f.Move(1, 0., 0.5);
    f.Run(1.4, 0.);
    EXPECT_EQ(f.Find(1)->zeroCount, 1u);
    f.Move(1, 0.5, 0.5);
    f.Run(1.4, 0.);
    EXPECT_EQ(f.Find(1)->zeroCount, 0u);
}

TEST(MultistarRefine, MissesAndTheReferenceResetAfterTen)
{
    Fixture f;
    f.AddStar(1, 100, 100);
    f.Move(1, 20., 0.5); // far from the primary, and not zero on an axis
    for (unsigned int i = 1; i <= 10; i++)
    {
        f.log.clear();
        multistar_refine::Result r = f.Run(1.4, 0.);
        EXPECT_FALSE(r.refined); // nothing averaged
        EXPECT_EQ(f.Find(1)->missCount, i);
        EXPECT_EQ(f.log.size(), 1u);
        EXPECT_EQ(f.log[0], "MultiStar: [#1 20.00,0.50,0.00,M" + std::to_string(i) + "] \n");
    }
    f.log.clear();
    f.Run(1.4, 0.);
    EXPECT_EQ(f.log[0], "MultiStar: [#1 20.00,0.50,0.00,R] \n");
    EXPECT_EQ(f.Find(1)->missCount, 0u);
    // referenced to where it is now, the field being at the primary's offset: the field's zero does not move
    EXPECT_DOUBLE_EQ(f.Find(1)->referencePoint.X, 120.);
    EXPECT_DOUBLE_EQ(f.Find(1)->referenceOffset.X, 1.4);
    // a usable frame takes a miss off
    f.stars[1].missCount = 3;
    f.Move(1, 0.5, 0.5);
    f.Run(1.4, 0.);
    EXPECT_EQ(f.Find(1)->missCount, 2u);
}

TEST(MultistarRefine, MaxStarsCapsTheStarsUsed)
{
    Fixture f;
    f.frame.maxStars = 3;
    for (int id = 1; id <= 5; id++)
    {
        f.AddStar(id, 100. * id, 100);
        f.Move(id, 1.0, 0.);
    }
    multistar_refine::Result r = f.Run(1.4, 0.);
    EXPECT_EQ(r.starsUsed, 3u);
    EXPECT_EQ(f.sky.calls.size(), 2u);
}

TEST(MultistarRefine, LostStarIsLookedForAtItsOffsetFromThePrimary)
{
    Fixture f;
    f.AddStar(1, 120, 130);
    f.Run(1.4, 0.); // not found
    EXPECT_TRUE(f.Find(1)->wasLost);
    EXPECT_EQ(f.log[0], "MultiStar: [#1 0.00,0.00,0.00,L] \n");
    f.frame.primaryX = 510;
    f.frame.primaryY = 405;
    f.sky.calls.clear();
    f.Move(1, 1.0, 0.);
    f.Run(1.4, 0.);
    ASSERT_EQ(f.sky.calls.size(), 1u);
    EXPECT_DOUBLE_EQ(f.sky.calls[0].x, 510 + (120 - 500));
    EXPECT_DOUBLE_EQ(f.sky.calls[0].y, 405 + (130 - 400));
    EXPECT_FALSE(f.Find(1)->wasLost);
}

TEST(MultistarRefine, LockPositionMoveReReferencesAfterTheStabilisation)
{
    // GuiderMultiStar::SetLockPosition sets lockPositionMoved and stabilizing
    for (bool valid : { true, false })
    {
        Fixture f;
        f.validPositions = valid;
        f.AddStar(1, 100, 100);
        f.AddStar(2, 200, 100);
        f.Move(1, 3.0, 1.0);
        f.state.stabilizing = true;
        f.state.lockPositionMoved = true;
        f.frame.primaryX = 503;
        multistar_refine::Result r = f.Run(0.5, 0.); // within 2 sigma
        EXPECT_FALSE(r.refined);
        EXPECT_FALSE(f.state.stabilizing);
        EXPECT_FALSE(f.state.lockPositionMoved);
        ASSERT_EQ(f.sky.calls.size(), 2u);
        EXPECT_TRUE(f.sky.calls[0].verbose);
        // at the expected position when it is valid, else where last found
        EXPECT_DOUBLE_EQ(f.sky.calls[0].x, valid ? 503 + (100 - 500) : 100);
        EXPECT_FALSE(f.Find(1)->wasLost);
        EXPECT_TRUE(f.Find(2)->wasLost);
        EXPECT_EQ(f.Find(1)->referenceFrames, 0u);
        EXPECT_EQ(f.log[1], "MultiStar: updating star positions after lock position change\n");
        // the next frame gives the reference: where the star is, less the primary's error at that moment (#343)
        r = f.Run(0.7, 0.2);
        EXPECT_FALSE(r.refined);
        EXPECT_DOUBLE_EQ(f.Find(1)->referencePoint.X, 103.);
        EXPECT_DOUBLE_EQ(f.Find(1)->referencePoint.Y, 101.);
        EXPECT_DOUBLE_EQ(f.Find(1)->referenceOffset.X, 0.7);
        EXPECT_DOUBLE_EQ(f.Find(1)->referenceOffset.Y, 0.2);
        EXPECT_EQ(f.log.back(), "MultiStar: [#1 0.00,0.00,0.00,R] [#2 0.00,0.00,0.00,L] \n");
    }
}

TEST(MultistarRefine, StarLostAcrossALockMoveGetsAReferenceWhenItIsBack)
{
    // The lock moved by 1 px while star 2 was lost: with its old reference it would read 1 px too much
    Fixture f;
    f.AddStar(1, 100, 100);
    f.AddStar(2, 200, 100);
    f.Move(1, 1.1, 0.1);
    f.state.stabilizing = f.state.lockPositionMoved = true;
    f.Run(0.1, 0.);
    f.Run(0.1, 0.); // star 1 gets its reference
    f.Move(1, 0.2, 0.1); // from there
    f.Move(2, 1.2, 0.1);
    multistar_refine::Result r = f.Run(0.3, 0.);
    EXPECT_NEAR(r.offsetX, 0.3, 1e-12); // the primary and star 1
    EXPECT_EQ(f.log.back().substr(0, 20), "refined, 1 included,");
    EXPECT_DOUBLE_EQ(f.Find(2)->referencePoint.X, 201.2);
    EXPECT_DOUBLE_EQ(f.Find(2)->referenceOffset.X, 0.3);
}

TEST(MultistarRefine, PrimaryFarFromTheFieldIsLeftOut)
{
    // a cosmic ray on the primary: the others say where the field is
    Fixture f;
    for (int id = 1; id <= 4; id++)
    {
        f.AddStar(id, 100. * id, 100);
        f.Move(id, 0.4 + 0.05 * id, 0.1 * (id % 2) - 0.05);
    }
    multistar_refine::Result r = f.Run(3.0, 0.2);
    EXPECT_TRUE(r.refined);
    EXPECT_NEAR(r.offsetX, 0.525, 1e-12);
    EXPECT_EQ(f.log[0].substr(0, 38), "MultiStar: [#0 3.00,0.20,0.00,M1] [#1 ");
}

// ---------------------------------------------------------------------------------------------------------------
// A simulated field with a known true offset (#343)
// ---------------------------------------------------------------------------------------------------------------

namespace
{
struct Field
{
    enum
    {
        ODD_STAR = 3 // the one that wanders, or is a hot pixel
    };

    std::mt19937_64 rng;
    std::normal_distribution<double> normal { 0., 1. };
    std::vector<TestStar> stars;
    std::vector<Point> sky; // the true positions, without the field's offset
    std::vector<double> sigma; // each star's own noise, px per axis
    std::vector<Point> seen; // where each is found on this frame
    multistar_refine::State state;
    DescriptiveStats stats;
    Point lock;
    bool hotPixel = false;
    double wander = 0.;
    double primaryX = 0., primaryY = 0.; // the primary's offset on the last frame

    Field(uint64_t seed, int count) : rng(seed)
    {
        for (int i = 0; i < count; i++)
        {
            TestStar s;
            s.id = i;
            s.SNR = i ? 60. - 5. * i : 70.;
            sigma.push_back(0.12 * (0.6 + 0.4 * 70. / s.SNR));
            sky.push_back({ 100. + 90. * i, 100. + (i * 137) % 700 });
            s.X = s.referencePoint.X = sky[i].X + (i ? sigma[i] * normal(rng) : 0.);
            s.Y = s.referencePoint.Y = sky[i].Y + (i ? sigma[i] * normal(rng) : 0.);
            s.offsetFromPrimary = { sky[i].X - sky[0].X, sky[i].Y - sky[0].Y };
            stars.push_back(s);
        }
        lock = sky[0];
        seen.resize(sky.size());
    }

    void MoveLock(double dx, double dy)
    {
        lock.X += dx;
        lock.Y += dy;
        state.lockPositionMoved = state.stabilizing = true;
    }

    // One frame with the field at (x, y) from where it started; the offset the guider would use
    Point Frame(double x, double y)
    {
        for (size_t i = 0; i < sky.size(); i++)
            seen[i] = { sky[i].X + x + sigma[i] * normal(rng), sky[i].Y + y + sigma[i] * normal(rng) };
        if (sky.size() > ODD_STAR)
        {
            seen[ODD_STAR].X += wander;
            if (hotPixel)
                seen[ODD_STAR] = { sky[ODD_STAR].X + 0.02 * normal(rng), sky[ODD_STAR].Y + 0.02 * normal(rng) };
        }
        multistar_refine::Frame frame;
        frame.primaryX = seen[0].X;
        frame.primaryY = seen[0].Y;
        frame.primarySNR = 70.;
        frame.offsetX = primaryX = seen[0].X - lock.X;
        frame.offsetY = primaryY = seen[0].Y - lock.Y;
        frame.maxStars = 9;
        frame.stabilitySigmaX = 5;
        auto find = [this](TestStar& s, double, double, bool)
        {
            s.X = seen[s.id].X;
            s.Y = seen[s.id].Y;
            return true;
        };
        multistar_refine::Result r = multistar_refine::Refine(
            stars, frame, state, stats, find, [](double, double) { return true; }, [](const std::string&) {});
        return r.refined ? Point { r.offsetX, r.offsetY } : Point { frame.offsetX, frame.offsetY };
    }
};

enum class Odd
{
    None,
    Wandering,
    HotPixel,
};

// The part of a lasting shift of the field that comes back: the mean along the shift over 40 frames, less that over
// the 40 frames before, over many fields
double Recovered(int count, double shift, double common, Odd odd)
{
    const int FIELDS = 200, WARM_UP = 20, FRAMES = 40;
    double sum = 0.;
    for (int seed = 1; seed <= FIELDS; seed++)
    {
        Field field(seed, count);
        field.hotPixel = odd == Odd::HotPixel;
        double const dirX = cos(0.7 * seed), dirY = sin(0.7 * seed);
        for (int i = 0; i < WARM_UP + 2 * FRAMES; i++)
        {
            double const s = i < WARM_UP + FRAMES ? 0. : shift;
            double const x = common * field.normal(field.rng), y = common * field.normal(field.rng);
            if (odd == Odd::Wandering)
                field.wander += 0.05;
            Point const o = field.Frame(x + s * dirX, y + s * dirY);
            double const along = (o.X - x) * dirX + (o.Y - y) * dirY;
            if (i >= WARM_UP)
                sum += i < WARM_UP + FRAMES ? -along : along;
        }
    }
    return sum / FRAMES / FIELDS / shift;
}
} // namespace

TEST(MultistarTruth, ALastingShiftOfTheFieldIsReportedWhole)
{
    // 50-60 % before #343
    for (int count : { 2, 3, 9 })
        for (double common : { 0., 0.1 })
            for (double shift : { 0.1, 0.2, 0.3, 0.4, 0.5, 0.8 })
            {
                double const got = Recovered(count, shift, common, Odd::None);
                EXPECT_GE(got, 0.95) << count << " stars, " << shift << " px, common movement " << common;
                EXPECT_LE(got, 1.10) << count << " stars, " << shift << " px, common movement " << common;
            }
}

TEST(MultistarTruth, OneWanderingStarOrHotPixelDoesNotHideTheShift)
{
    for (Odd odd : { Odd::Wandering, Odd::HotPixel })
        for (double common : { 0., 0.1 })
            for (double shift : { 0.1, 0.3, 0.5 })
            {
                double const got = Recovered(9, shift, common, odd);
                EXPECT_GE(got, 0.95) << shift << " px, common movement " << common << ", odd star " << static_cast<int>(odd);
                EXPECT_LE(got, 1.10) << shift << " px, common movement " << common << ", odd star " << static_cast<int>(odd);
            }
}

TEST(MultistarTruth, AHotPixelIsDroppedAndNoRealStarIs)
{
    for (int seed = 1; seed <= 100; seed++)
        for (bool hot : { false, true })
        {
            Field field(seed, 9);
            field.hotPixel = hot;
            for (int i = 0; i < 100; i++)
                field.Frame(0.15 * field.normal(field.rng), 0.15 * field.normal(field.rng));
            ASSERT_EQ(field.stars.size(), hot ? 8u : 9u) << "seed " << seed;
            for (const TestStar& s : field.stars)
                ASSERT_TRUE(!hot || s.id != Field::ODD_STAR) << "seed " << seed;
        }
}

TEST(MultistarTruth, AStarThatJumpsIsRejectedAndThenReferencedAgain)
{
    for (int seed = 1; seed <= 50; seed++)
    {
        Field field(seed, 9);
        for (int i = 0; i < 30; i++)
            field.Frame(0., 0.);
        field.wander = 2.;
        double before = 0., after = 0.;
        unsigned int misses = 0;
        for (int i = 0; i < 60; i++)
        {
            double const x = field.Frame(0.3, 0.).X;
            (i < 10 ? before : after) += x;
            misses = std::max(misses, field.stars[Field::ODD_STAR].missCount);
        }
        EXPECT_EQ(misses, 10u) << "seed " << seed;
        // 0.3 px, not 0.3 + 2 px / 9 with the star in, and the same once it is back with a new reference
        EXPECT_NEAR(before / 10, 0.3, 0.17) << "seed " << seed;
        EXPECT_NEAR(after / 50, 0.3, 0.14) << "seed " << seed;
        // its new reference has the field at 0.3 px, so it reads the field's offset, not zero
        TestStar const& odd = field.stars[Field::ODD_STAR];
        EXPECT_NEAR(odd.referencePoint.X - odd.referenceOffset.X, field.sky[Field::ODD_STAR].X + 2., 0.65) << "seed " << seed;
    }
}

TEST(MultistarTruth, ALockMoveKeepsTheFieldsOffset)
{
    // The references are taken again after a dither, on a frame where the primary is off the lock: taken as they are,
    // that error became the secondary stars' zero, and the mean lost most of it
    double sum = 0.;
    const int FIELDS = 200;
    for (int seed = 1; seed <= FIELDS; seed++)
    {
        Field field(seed, 9);
        for (int i = 0; i < 20; i++)
            field.Frame(0., 0.);
        field.MoveLock(3., 0.);
        for (int i = 0; i < 40; i++) // settled 0.2 px off the new lock
        {
            double const x = field.Frame(3.2, 0.).X;
            if (i >= 10)
                sum += x / 30;
        }
        EXPECT_FALSE(field.state.lockPositionMoved);
    }
    EXPECT_NEAR(sum / FIELDS, 0.2, 0.01);
}

TEST(MultistarTruth, GuidesBetterThanOneStar)
{
    // The issue's closed loop: periodic error and drift, a controller that takes out 70 % of what it sees. Before #343
    // the true field RMS was 0.17 px here, against 0.12 px with one star.
    auto rms = [](bool multiStar)
    {
        double sumSq = 0.;
        int n = 0;
        for (int seed = 1; seed <= 40; seed++)
        {
            Field field(seed, 9);
            double corrected = 0.;
            for (int i = 0; i < 400; i++)
            {
                double const mount = 2.5 * sin(2. * M_PI * i / 200.) + 0.01 * i;
                double const x = mount - corrected;
                Point const o = field.Frame(x, 0.);
                corrected += 0.7 * (multiStar ? o.X : field.primaryX);
                if (i >= 50)
                {
                    sumSq += x * x;
                    n++;
                }
            }
        }
        return sqrt(sumSq / n);
    };
    double const one = rms(false), multi = rms(true);
    RecordProperty("one_star_rms_milli_px", static_cast<int>(1000 * one));
    RecordProperty("multi_star_rms_milli_px", static_cast<int>(1000 * multi));
    EXPECT_LT(multi, 0.95 * one) << "one star " << one << " px, multi-star " << multi << " px";
}
