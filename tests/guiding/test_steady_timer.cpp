// SteadyTimer (#369): the timer behind the connect retry's tick, the shutdown signal's poll and the ConfigurationChange
// debounce, with a queue in place of the main loop

#include "steady_timer.h"

#include <gtest/gtest.h>

#include <chrono>
#include <deque>
#include <mutex>
#include <thread>

namespace
{
struct Loop
{
    std::mutex mutex;
    std::deque<SteadyTimer::Call> calls;

    SteadyTimer::Post Post()
    {
        return [this](const SteadyTimer::Call& call)
        {
            std::lock_guard<std::mutex> lock(mutex);
            calls.push_back(call);
        };
    }
    size_t Waiting()
    {
        std::lock_guard<std::mutex> lock(mutex);
        return calls.size();
    }
    bool RunOne()
    {
        SteadyTimer::Call call;
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (calls.empty())
                return false;
            call = calls.front();
            calls.pop_front();
        }
        call();
        return true;
    }
    // Runs calls until count of them ran; false after 10 s
    bool Run(int count)
    {
        for (int i = 0; i < 10000 && count > 0; i++)
        {
            if (RunOne())
                --count;
            else
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return count == 0;
    }
};
} // namespace

TEST(SteadyTimer, TicksUntilStopped)
{
    Loop loop;
    int ticks = 0;
    SteadyTimer timer([&]() { ++ticks; }, loop.Post());
    EXPECT_FALSE(timer.IsRunning());
    auto const start = std::chrono::steady_clock::now();
    ASSERT_TRUE(timer.Start(20));
    EXPECT_TRUE(timer.IsRunning());
    ASSERT_TRUE(loop.Run(3));
    EXPECT_GE(std::chrono::steady_clock::now() - start, std::chrono::milliseconds(60));
    EXPECT_EQ(ticks, 3);
    timer.Stop();
    EXPECT_FALSE(timer.IsRunning());
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    while (loop.RunOne())
        ;
    EXPECT_EQ(ticks, 3);
}

TEST(SteadyTimer, ABusyMainThreadGetsOneTickNotAllItMissed)
{
    Loop loop;
    SteadyTimer timer([]() {}, loop.Post());
    ASSERT_TRUE(timer.Start(1));
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    EXPECT_EQ(loop.Waiting(), 1u);
}

TEST(SteadyTimer, NoCallComesAfterStopOrAfterTheTimerIsGone)
{
    Loop loop;
    int ticks = 0;
    {
        SteadyTimer timer([&]() { ++ticks; }, loop.Post());
        ASSERT_TRUE(timer.Start(1));
        while (loop.Waiting() == 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        timer.Stop();
        EXPECT_TRUE(loop.RunOne());
        timer.StartOnce();
    }
    EXPECT_TRUE(loop.RunOne());
    EXPECT_EQ(ticks, 0);
}

TEST(SteadyTimer, OnceRunsOnceAndIsOverByThen)
{
    Loop loop;
    int calls = 0;
    SteadyTimer *self = nullptr;
    SteadyTimer timer(
        [&]()
        {
            ++calls;
            EXPECT_FALSE(self->IsRunning());
        },
        loop.Post());
    self = &timer;
    timer.StartOnce();
    EXPECT_TRUE(timer.IsRunning());
    EXPECT_EQ(calls, 0);
    EXPECT_TRUE(loop.RunOne());
    EXPECT_FALSE(loop.RunOne());
    EXPECT_EQ(calls, 1);
}

TEST(SteadyTimer, CanBeStoppedAndStartedFromItsOwnTick)
{
    Loop loop;
    int ticks = 0;
    SteadyTimer *self = nullptr;
    SteadyTimer timer(
        [&]()
        {
            if (++ticks == 1)
                EXPECT_TRUE(self->Start(1));
            else
                self->Stop();
        },
        loop.Post());
    self = &timer;
    ASSERT_TRUE(timer.Start(1));
    // the first run can have posted another call by the time it is replaced; that one does nothing
    for (int i = 0; i < 10000 && ticks < 2; i++)
    {
        if (!loop.RunOne())
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    EXPECT_EQ(ticks, 2);
    EXPECT_FALSE(timer.IsRunning());
}
