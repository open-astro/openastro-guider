/*
 *  steady_timer.cpp
 *  PHD Guiding
 */

#include "steady_timer.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <system_error>

struct SteadyTimer::Run
{
    std::mutex mutex;
    std::condition_variable wake;
    std::atomic<bool> stopped { false };
    std::atomic<bool> posted { false };
};

SteadyTimer::SteadyTimer(const Call& onTick, const Post& post) : m_onTick(onTick), m_post(post) { }

SteadyTimer::~SteadyTimer()
{
    Stop();
}

bool SteadyTimer::Start(int periodMs)
{
    Stop();
    std::shared_ptr<Run> const run = std::make_shared<Run>();
    try
    {
        m_thread = std::thread(
            [run, periodMs, onTick = m_onTick, post = m_post]()
            {
                std::unique_lock<std::mutex> lock(run->mutex);
                // wait_for waits on the steady clock
                while (!run->wake.wait_for(lock, std::chrono::milliseconds(periodMs), [&run]() { return run->stopped.load(); }))
                {
                    if (run->posted.exchange(true))
                        continue;
                    lock.unlock();
                    post(
                        [run, onTick]()
                        {
                            run->posted = false;
                            if (!run->stopped)
                                onTick();
                        });
                    lock.lock();
                }
            });
    }
    catch (const std::system_error&)
    {
        return false;
    }
    m_run = run;
    return true;
}

void SteadyTimer::StartOnce()
{
    Stop();
    std::shared_ptr<Run> const run = std::make_shared<Run>();
    m_run = run;
    m_post(
        [run, onTick = m_onTick]()
        {
            if (!run->stopped.exchange(true))
                onTick();
        });
}

void SteadyTimer::Stop()
{
    if (m_run)
    {
        {
            std::lock_guard<std::mutex> lock(m_run->mutex);
            m_run->stopped = true;
        }
        m_run->wake.notify_all();
        m_run.reset();
    }
    if (m_thread.joinable())
        m_thread.join();
}

bool SteadyTimer::IsRunning() const
{
    return m_run && !m_run->stopped;
}
