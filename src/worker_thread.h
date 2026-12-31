/*
 *  worker_thread.h
 *  PHD Guiding
 *
 *  Created by Bret McKee
 *  Copyright (c) 2012 Bret McKee
 *  All rights reserved.
 *
 *  This source code is distributed under the following "BSD" license
 *  Redistribution and use in source and binary forms, with or without
 *  modification, are permitted provided that the following conditions are met:
 *    Redistributions of source code must retain the above copyright notice,
 *     this list of conditions and the following disclaimer.
 *    Redistributions in binary form must reproduce the above copyright notice,
 *     this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 *    Neither the name of Bret McKee, Dad Dog Development,
 *     Craig Stark, Stark Labs nor the names of its
 *     contributors may be used to endorse or promote products derived from
 *     this software without specific prior written permission.
 *
 *  THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 *  AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 *  IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 *  ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
 *  LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 *  CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 *  SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 *  INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 *  CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 *  ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 *  POSSIBILITY OF SUCH DAMAGE.
 *
 */

#ifndef WORKER_THREAD_H_INCLUDED
#define WORKER_THREAD_H_INCLUDED

#include "monotonic_timers.h"

#include <atomic>

class MyFrame;

/*
 * There are two worker threads in PHD.  The primary thread handles all exposure requests,
 * and move requests for the first mount.  The secondary thread handles move requests for the
 * second mount, so that on systems with two mounts (probably an AO and a telescope), the
 * second mount can be moving while we image and guide with the first mount.
 *
 * The worker threads have three queues, one for move requests (higher priority)
 * and one for exposure requests (lower priority) and one "wakeup queue". The wx queue
 * routines do not have a way to wait on multiple queues, so there is no easy way
 * to implement the dual queue priority model without a third queue.
 *
 * When something is enqueued on either of the work queues, a dummy message is
 * also enqueued on the wakeup queue, which wakes the thread up.  It then finds
 * the work item by looking first on the high priority queue and then the low
 * priority queue.
 *
 */

struct EXPOSE_REQUEST
{
    usImage *pImage;
    CaptureParams captureParams;
    int delayMs; // sleep before the exposure; MyFrame::GetExposureDelay on the main thread (#182)
    NOISE_REDUCTION_METHOD noiseReduction; // applied after the capture; read on the main thread (#210)
};

struct MOVE_REQUEST
{
    Mount *mount;
    int duration;
    GUIDE_DIRECTION direction;
    bool axisMove;
    unsigned int moveOptions;
    Mount::MOVE_RESULT moveResult;
    GuiderOffset ofs;
};

struct MoveCompleteEvent : public wxThreadEvent
{
    unsigned int moveOptions;
    Mount::MOVE_RESULT result;
    Mount *mount;
    PHD_Point mountMoved; // an offset move's GuiderOffset::mountMoved (#165)

    MoveCompleteEvent(const MOVE_REQUEST& move);
};

class WorkerThread : public wxThread
{
    // types and routines for the server->worker message queue
    enum WORKER_REQUEST_TYPE
    {
        REQUEST_NONE, // not used
        REQUEST_TERMINATE,
        REQUEST_EXPOSE,
        REQUEST_MOVE,
    };

    /*
     * this struct is passed through the message queue to the worker thread
     * to request work
     */
    struct WORKER_THREAD_REQUEST
    {
        WORKER_REQUEST_TYPE request;
        struct // we'd prefer a union, but the request types are not POD
        {
            EXPOSE_REQUEST expose;
            MOVE_REQUEST move;
        } args;
    };

    MyFrame *m_pFrame;
    volatile unsigned int m_interruptRequested;
    volatile bool m_killable;
    wxMessageQueue<bool> m_wakeupQueue;
    wxMessageQueue<WORKER_THREAD_REQUEST> m_highPriorityQueue;
    wxMessageQueue<WORKER_THREAD_REQUEST> m_lowPriorityQueue;
    bool m_skipSendExposeComplete;
    static thread_local const std::atomic<unsigned int> *s_interruptSource; // InterruptSource

public:
    enum InterruptBits
    {
        _BITNR_STOP,
        _BITNR_TERMINATE,
        _BITNR_CANCEL,

        INT_STOP = (1 << _BITNR_STOP),
        INT_TERMINATE = (1 << _BITNR_TERMINATE),
        // cancel_dark_build: set only for the dark-capture thread, through InterruptSource
        INT_CANCEL = (1 << _BITNR_CANCEL),

        INT_ANY = (INT_STOP | INT_TERMINATE | INT_CANCEL),
    };

    WorkerThread(MyFrame *pFrame);
    ~WorkerThread(void);

    static WorkerThread *This(void);

private:
    wxThread::ExitCode Entry();

    /*
     * A worker thread is used only for long running tasks:
     *   - take an image
     *   - guide
     *
     */

    /*
     *
     * These are the routines for processing requests on the worker
     * thread.  For most requests there are 4 routines:
     * - a routine to post a request on the worker thread queue (EnqueueWorkerThread...)
     *      - arguments are passed in a struct for ARGS_....
     * - a routine called from Guider::Entry() which does the work Handle...)
     * - a routine called when the work is done that enqueues an event (SendWorkerThread...)
     * - the routine that is called in response to the receipt of that event (OnWorkerThread...)
     *
     */

    /*************      Terminate      **************************/
public:
    void RequestStop(void);
    void EnqueueWorkerThreadTerminateRequest(void);
    static unsigned int InterruptRequested(void);
    static unsigned int StopRequested(void);
    static unsigned int TerminateRequested(void);
    static unsigned int MilliSleep(int ms, unsigned int checkInterrupts = INT_TERMINATE);

    // While one is alive, InterruptRequested and MilliSleep on its thread read `bits` (InterruptBits). For a
    // thread that is not a worker thread and runs a camera capture (the dark builds); without one such a
    // thread cannot be interrupted.
    class InterruptSource
    {
    public:
        explicit InterruptSource(const std::atomic<unsigned int>& bits) { s_interruptSource = &bits; }
        ~InterruptSource() { s_interruptSource = nullptr; }
        InterruptSource(const InterruptSource&) = delete;
        InterruptSource& operator=(const InterruptSource&) = delete;
    };

    bool IsKillable() const;
    bool SetKillable(bool killable);

protected:
    // there is no struct ARGS_TERMINATE
    // there is no HandleTerminate(ARGS_TERMINATE *pArgs) routine
    // there is no HandleTerminate(ARGS_TERMINATE *pArgs) routine
    // there is no void SendWorkerTerminiateComplete(bool bError);
    // there is no void OnWorkerThreadTerminateComplete(wxThreadEvent& event);

    /*************      Expose      **************************/
public:
    void EnqueueWorkerThreadExposeRequest(usImage *pImage, const CaptureParams& captureParams, int delayMs,
                                          NOISE_REDUCTION_METHOD noiseReduction);
    void SetSkipExposeComplete();

protected:
    bool HandleExpose(EXPOSE_REQUEST *args);
    void SendWorkerThreadExposeComplete(usImage *pImage, bool bError);
    // in the frame class: void MyFrame::OnWorkerThreadExposeComplete(wxThreadEvent& event);

    /*************      Guide       **************************/
public:
    void EnqueueWorkerThreadMoveRequest(Mount *mount, const GuiderOffset& ofs, unsigned int moveOptions);
    void EnqueueWorkerThreadAxisMove(Mount *mount, const GUIDE_DIRECTION direction, int duration, unsigned int moveOptions);

protected:
    void HandleMove(MOVE_REQUEST *args);
    void SendWorkerThreadMoveComplete(const MOVE_REQUEST& move);
    // in the frame class: void MyFrame::OnMoveComplete(wxThreadEvent& event);

    void EnqueueMessage(const WORKER_THREAD_REQUEST& message);
};

inline void WorkerThread::RequestStop(void)
{
    m_interruptRequested |= INT_STOP;
}

inline WorkerThread *WorkerThread::This(void)
{
    return static_cast<WorkerThread *>(wxThread::This());
}

inline unsigned int WorkerThread::InterruptRequested(void)
{
    WorkerThread *thr = WorkerThread::This();
    if (thr)
        return thr->m_interruptRequested;
    return s_interruptSource ? s_interruptSource->load() : 0;
}

inline unsigned int WorkerThread::StopRequested(void)
{
    return InterruptRequested() & INT_STOP;
}

inline unsigned int WorkerThread::TerminateRequested(void)
{
    return InterruptRequested() & INT_TERMINATE;
}

inline bool WorkerThread::IsKillable(void) const
{
    return m_killable;
}

inline bool WorkerThread::SetKillable(bool killable)
{
    bool prev = m_killable;
    m_killable = killable;
    return prev;
}

class WorkerThreadKillGuard
{
    WorkerThread *m_thread;
    bool m_prev;

public:
    WorkerThreadKillGuard(WorkerThread *thread = WorkerThread::This()) : m_thread(thread)
    {
        m_prev = m_thread ? m_thread->SetKillable(false) : true;
    }
    ~WorkerThreadKillGuard()
    {
        if (m_thread)
            m_thread->SetKillable(m_prev);
    }
};

// On the steady clock (#369)
class Watchdog
{
    monotonic_timers::RunTimer m_timer;
    long m_timeout_ms;

public:
    Watchdog(unsigned int timeout_ms, unsigned int grace_period_ms) : m_timeout_ms(timeout_ms + grace_period_ms)
    {
        m_timer.Start();
    }
    long Time() const { return (long) m_timer.ElapsedMs(); }
    bool Expired(void) const { return Time() > m_timeout_ms; }
};

typedef Watchdog CameraWatchdog;
typedef Watchdog MountWatchdog;

#endif /* WORKER_THREAD_H_INCLUDED */
