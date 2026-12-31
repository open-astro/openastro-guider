// ShiftPoint (src/point.h): the lock position that follows a comet, moved by a rate times the time since it was set
// (#358). It took the time from the wall clock, so when a Pi without an RTC got its time during guiding, the lock
// jumped by the size of the step: 5.2 px for 600 s at 31.2 px/h.

#include <gtest/gtest.h>

#include <cassert>
#include <cmath>
#include <chrono>
#include <thread>

// What point.h took the time from: a wall clock this test steps. It must not be read any more
typedef long long wxLongLong_t;
namespace
{
long long g_wallMs = 1700000000000LL;
}
struct wxLongLong
{
    long long v;
    long long GetValue() const { return v; }
};
inline wxLongLong wxGetUTCTimeMillis()
{
    return { g_wallMs };
}

#include "point.h"

namespace
{
double NowS()
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
} // namespace

TEST(ShiftPoint, AWallClockStepDoesNotMoveTheLock)
{
    for (long long stepS : { 600, -600, 86400 })
    {
        ShiftPoint p;
        p.SetXY(300, 200);
        p.SetShiftRate(31.2 / 3600, -31.2 / 3600);
        g_wallMs += stepS * 1000;
        p.UpdateShift();
        EXPECT_NEAR(p.X, 300, 0.05) << stepS;
        EXPECT_NEAR(p.Y, 200, 0.05) << stepS;
    }
}

TEST(ShiftPoint, MovesByTheRateTimesTheTime)
{
    constexpr double RATE = 100; // px/s
    ShiftPoint p;
    p.SetXY(300, 200);
    double const before = NowS();
    p.SetShiftRate(RATE, -RATE / 2);
    double const started = NowS();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    double const least = NowS() - started;
    p.UpdateShift();
    double const most = NowS() - before;
    // the timer counts whole milliseconds
    EXPECT_GE(p.X - 300, RATE * (least - 0.002));
    EXPECT_LE(p.X - 300, RATE * (most + 0.002));
    EXPECT_NEAR(p.Y - 200, -(p.X - 300) / 2, 1e-9);
}

TEST(ShiftPoint, ANewPositionStartsTheShiftAgain)
{
    ShiftPoint p;
    p.SetXY(300, 200);
    p.SetShiftRate(100, 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    double const before = NowS();
    p.SetXY(400, 200);
    p.UpdateShift();
    EXPECT_LE(p.X - 400, 100 * (NowS() - before + 0.002));

    p.DisableShift();
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    double const x = p.X;
    p.UpdateShift();
    EXPECT_EQ(p.X, x);
}
