/*
 *  steady_timer.h
 *  PHD Guiding
 *
 *  A timer on the steady clock (#369). A running wxTimer of the console event
 *  loop expires at a time of the wall clock: when that is set back, the timer
 *  stands still for as long as the step. Kept free of wx so it can be unit
 *  tested (tests/guiding/test_steady_timer.cpp); its owner says how a call gets
 *  to the main thread, in the app with wxTheApp->CallAfter.
 */

#ifndef STEADY_TIMER_H_INCLUDED
#define STEADY_TIMER_H_INCLUDED

#include <functional>
#include <memory>
#include <thread>

// Used from the main thread only, which is also where the calls run.
class SteadyTimer
{
public:
    typedef std::function<void()> Call;
    typedef std::function<void(const Call&)> Post; // runs the call later on the main thread; called from any thread

    SteadyTimer(const Call& onTick, const Post& post);
    ~SteadyTimer();
    SteadyTimer(const SteadyTimer&) = delete;
    SteadyTimer& operator=(const SteadyTimer&) = delete;

    // Calls onTick every periodMs until Stop, never with more than one call waiting: a busy main thread misses ticks.
    // Returns false when no thread could be started.
    bool Start(int periodMs);

    // Calls onTick once, at the main loop's next pass. IsRunning is false by then.
    void StartOnce();

    // No call comes after this, not even one that is already posted. May be called from onTick.
    void Stop();

    bool IsRunning() const;

private:
    struct Run;

    Call m_onTick;
    Post m_post;
    std::shared_ptr<Run> m_run; // shared with the thread and with the posted calls
    std::thread m_thread;
};

#endif // STEADY_TIMER_H_INCLUDED
