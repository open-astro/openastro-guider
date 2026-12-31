// The Predictive PEC guider (contributions/MPI_IS_gaussian_process, gaussian_process_guider.cpp) over a long session and
// after its gear time was offset by a dither or a new target (#353). It keeps the last 8192 frames and resamples them to
// a grid of 5 s cells, at most the newest 2048, from which it finds the worm period and predicts.

#include <gtest/gtest.h>

#include "gaussian_process_guider.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>
#include <utility>
#include <vector>

namespace
{
constexpr double kPi = 3.14159265358979323846;
constexpr double kWorm = 480.0; // s
constexpr double kNoise = 0.25; // px

// The profile defaults, with the 480 s worm's period still to be found from 200 s
GaussianProcessGuider::guide_parameters Parameters()
{
    GaussianProcessGuider::guide_parameters p;
    p.control_gain_ = 0.6;
    p.min_periods_for_inference_ = 2;
    p.min_move_ = 0.2;
    p.SE0KLengthScale_ = 700;
    p.SE0KSignalVariance_ = 20;
    p.PKLengthScale_ = 10;
    p.PKPeriodLength_ = 200;
    p.PKSignalVariance_ = 20;
    p.SE1KLengthScale_ = 25;
    p.SE1KSignalVariance_ = 10;
    p.min_periods_for_period_estimation_ = 2;
    p.points_for_approximation_ = 100;
    p.prediction_gain_ = 0.5;
    p.compute_period_ = true;
    return p;
}

// The gear error in px with the worm at gear time t: the worm, its second harmonic and a drift
double Worm(double t)
{
    return 3 * std::sin(2 * kPi * t / kWorm) + 0.6 * std::sin(4 * kPi * t / kWorm + 1);
}
double Gear(double t)
{
    return Worm(t) + 0.003 * t;
}

double Period(const GaussianProcessGuider& g)
{
    return g.GetGPHyperparameters()[PKPeriodLength];
}

double g_now; // s

// The guider reads g_now for the time while one of these exists
struct TestClock
{
    explicit TestClock(double t)
    {
        g_now = t;
        GaussianProcessGuider::clock::test_now = []
        {
            return std::chrono::steady_clock::time_point(
                std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(g_now)));
        };
    }
    ~TestClock() { GaussianProcessGuider::clock::test_now = nullptr; }
};
} // namespace

// --- a long session ---

class LongSession : public ::testing::TestWithParam<double>
{
};

TEST_P(LongSession, KeepsTheWormPeriodForNineHours)
{
    // Once the first kept frame was over 2.8 h into the session, the period came from a made-up straight line and went
    // to about 1460 s, and was saved to the profile. Learning at once, so each estimate shows
    GaussianProcessGuider g(Parameters());
    g.reset();
    g.SetLearningRate(1.0);
    std::mt19937 rng(353);
    std::normal_distribution<double> noise(0, kNoise);
    double corr = 0;
    int hour = 1;
    for (double t = 0; t < 9.01 * 3600; t += GetParam())
    {
        double const m = Gear(t) - corr + noise(rng);
        double control = std::fabs(m) < 0.2 ? 0 : 0.7 * m;
        if (t >= hour * 3600.0)
        {
            control = g.result(m, 30, 2); // one real step an hour estimates the period
            EXPECT_NEAR(Period(g), kWorm, 0.01 * kWorm) << "hour " << hour;
            ++hour;
        }
        else
            g.inject_data_point(t, m, 30, control);
        corr += control;
    }
    EXPECT_GE(hour, 9);
}

INSTANTIATE_TEST_SUITE_P(FrameInterval, LongSession, ::testing::Values(1.4, 2.3, 3.3));

// --- the grid ---

namespace
{
Eigen::MatrixXd Grid(const std::vector<double>& t)
{
    GaussianProcessGuider g(Parameters());
    for (double x : t)
        g.inject_data_point(x, Gear(x), 30, 0);
    Eigen::VectorXd const times = Eigen::VectorXd::Map(t.data(), t.size());
    Eigen::VectorXd const error = times.unaryExpr(&Gear).array() - Gear(t[0]);
    return g.regularize_dataset(times, error, Eigen::VectorXd::Ones(t.size()));
}

std::vector<double> Frames(int n, double first, double interval)
{
    std::vector<double> t;
    for (int i = 0; i < n; i++)
        t.push_back(first + interval * i);
    return t;
}

// The first cells rise from the 0 the control sum starts at
void ExpectTheGearCurve(const Eigen::MatrixXd& r, double t0)
{
    for (int i = 3; i < r.cols(); i++)
    {
        ASSERT_NEAR(r(0, i) - r(0, i - 1), 5, 1e-6) << i;
        ASSERT_NEAR(r(1, i), Gear(r(0, i)) - Gear(t0), 0.4) << i;
        ASSERT_NEAR(r(2, i), 1, 0.05) << i;
    }
}
} // namespace

TEST(RegularGrid, KeepsTheNewestCells)
{
    std::vector<double> const t = Frames(8000, 12000, 2.3);
    Eigen::MatrixXd const r = Grid(t);
    ASSERT_EQ(r.cols(), 2048);
    EXPECT_GT(r(0, 2047), t.back() - 10); // the oldest cells were kept: this one was 5.6 h old
    ExpectTheGearCurve(r, t[0]);
}

TEST(RegularGrid, StartsAtTheFirstKeptFrame)
{
    std::vector<double> const t = Frames(1000, 12001, 1.4);
    Eigen::MatrixXd const r = Grid(t);
    EXPECT_GE(r(0, 0), t[0] - 10);
    EXPECT_GT(r(0, r.cols() - 1), t.back() - 10);
    ExpectTheGearCurve(r, t[0]);
}

TEST(RegularGrid, GearTimeSetBack)
{
    // the grid was sized by the last timestamp and written up to the largest: a heap overflow
    std::vector<double> t = Frames(130, 0, 2.3);
    for (double x : Frames(5, 259, 2.3))
        t.push_back(x);
    Eigen::MatrixXd const r = Grid(t);
    EXPECT_EQ(r.cols(), 60);
    EXPECT_TRUE(r.allFinite());
}

TEST(RegularGrid, HasACellForFramesWithinFiveSeconds)
{
    EXPECT_EQ(Grid(Frames(12, 0, 0.1)).cols(), 1);
    EXPECT_EQ(Grid(Frames(12, 12001, 0.1)).cols(), 1);
}

// --- guiding on after the gear time was offset ---

namespace
{
struct Session
{
    double rms = 0; // px, of the true error after the stop
    int resets = 0;
    double period = 0;
};

// Guides on the worm at 2 s exposures for an hour, stops for a time, during which the worm goes on by that time and
// offset (a slew to another RA), and guides on for 40 minutes with the offset GuidingStarted passes on
Session StopAndResume(double stop, double offset, unsigned int seed)
{
    TestClock const clock(1000);
    GaussianProcessGuider::guide_parameters p = Parameters();
    p.PKPeriodLength_ = kWorm;
    GaussianProcessGuider g(p);
    g.reset();
    g.SetLearningRate(0.01);
    std::mt19937 rng(seed);
    std::normal_distribution<double> noise(0, kNoise);
    double const t0 = g_now;
    double worm = 0, corr = 0, sum = 0;
    int n = 0, settle = 0;
    size_t frames = 0;
    Session s;
    auto gear = [&](double t) { return Worm(t - t0 + worm) + 0.003 * (t - t0); };
    auto guide = [&](double until, double countFrom)
    {
        while (g_now < until)
        {
            double const error = gear(g_now + 1) - corr; // in the middle of the exposure
            g_now += 2.3;
            double const control = g.result(error + noise(rng), 30, 2);
            s.resets += g.get_number_of_measurements() < frames;
            frames = g.get_number_of_measurements();
            corr += control;
            g_now += std::min(std::fabs(control) / 3.75, 2.5); // the pulse, at half the sidereal rate
            if (settle > 0 && --settle == 0)
                g.GuidingDitherSettleDone(true);
            if (g_now > countFrom)
            {
                sum += error * error;
                n++;
            }
        }
    };
    guide(t0 + 3600, 1e18);
    double const before = gear(g_now);
    g_now += stop;
    worm += offset;
    corr += gear(g_now) - before; // the star is on the lock position again
    g.GuidingDithered(offset, 1.0);
    settle = 8;
    double const resumed = g_now;
    guide(resumed + 2400, resumed + 60);
    s.rms = std::sqrt(sum / n);
    s.period = Period(g);
    return s;
}
} // namespace

TEST(GearTimeOffset, GuidesOnAsWellAsWithoutOne)
{
    // UpdateGP asked for its best accuracy at the time without the offset the data have, so the prediction came from
    // points up to the offset away: 35 % worse at +50 s
    constexpr unsigned int SEED = 1;
    Session const none = StopAndResume(60, 0, SEED);
    EXPECT_NEAR(none.period, kWorm, 0.02 * kWorm);
    // GuidingStarted keeps the model when the worm is 0 to 40 % of a turn ahead: stop + offset is 0 to 192 s here
    for (auto [stop, offset] : { std::pair(300.0, -290.0), std::pair(60.0, -50.0), std::pair(60.0, 50.0) })
    {
        Session const s = StopAndResume(stop, offset, SEED);
        EXPECT_LT(s.rms, 1.1 * none.rms) << "offset " << offset << " s";
        EXPECT_EQ(s.resets, 0) << "offset " << offset << " s"; // what it learned is kept
        EXPECT_NEAR(s.period, kWorm, 0.02 * kWorm) << "offset " << offset << " s";
    }
}

// --- a gap in the data ---

namespace
{
// Guides for two hours, gets no data for a time (guiding paused with "full", or the guide output off) while the mount
// tracks on, and guides for 40 minutes more. The largest error of the period after the gap, and if the model started over
struct AfterGap
{
    double periodError = 0;
    bool reset = false;
};

AfterGap GuideOverAGap(double gap)
{
    TestClock const clock(1000);
    GaussianProcessGuider::guide_parameters p = Parameters();
    p.PKPeriodLength_ = kWorm;
    GaussianProcessGuider g(p);
    g.reset();
    g.SetLearningRate(0.01);
    std::mt19937 rng(1);
    std::normal_distribution<double> noise(0, kNoise);
    double const t0 = g_now;
    double corr = 0;
    auto frame = [&]
    {
        double const error = Gear(g_now - t0) - corr;
        g_now += 3;
        corr += g.result(error + noise(rng), 30, 2);
    };
    while (g_now < t0 + 7200)
        frame();
    size_t const frames = g.get_number_of_measurements();
    double const before = Gear(g_now - t0);
    g_now += gap;
    corr += Gear(g_now - t0) - before; // the star is on the lock position again
    double const resumed = g_now;
    AfterGap after;
    frame();
    after.reset = g.get_number_of_measurements() < frames;
    while (g_now < resumed + 2400)
    {
        frame();
        after.periodError = std::max(after.periodError, std::fabs(Period(g) - kWorm));
    }
    return after;
}
} // namespace

TEST(DataGap, ALongOneDoesNotChangeTheWormPeriod)
{
    // The grid has a straight line for the gap. Over 2.25 h of it were most of the newest 2048 cells, and the period
    // went to 900 to 1400 s within 20 minutes
    AfterGap const after = GuideOverAGap(2.5 * 3600);
    EXPECT_TRUE(after.reset);
    EXPECT_LT(after.periodError, 0.02 * kWorm);
}

TEST(DataGap, AShortOneKeepsTheModel)
{
    AfterGap const after = GuideOverAGap(1800);
    EXPECT_FALSE(after.reset);
    EXPECT_LT(after.periodError, 0.02 * kWorm);
}
