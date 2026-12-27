/*
 *  exposure_abort.h
 *  PHD Guiding
 *
 *  What a running camera exposure does when it is asked to end early: a stop
 *  of the worker thread (stop_capture, shutdown) or cancel_dark_build
 *  (open-astro/openastro-ara#2321).
 *  Kept free of wx so it can be unit tested (tests/camera/test_exposure_abort.cpp).
 */

#ifndef EXPOSURE_ABORT_H_INCLUDED
#define EXPOSURE_ABORT_H_INCLUDED

namespace ExposureAbort
{
// Who asked for the exposure to end
struct Requested
{
    bool terminate = false; // the thread must end now
    bool stop = false; // capture stops; the frame is not wanted and nothing waits for the camera
    bool cancel = false; // the frame is not wanted, but the camera must be idle when the capture returns
};

// What came of asking the camera to abort
enum class Outcome
{
    Unsupported, // the camera can neither abort nor stop an exposure
    Failed, // the call failed, so the exposure may still run
    Acknowledged,
};

enum class Step
{
    Wait, // go on waiting for the image
    Abort, // ask the camera to abort (once), then report the outcome through Aborted
    GiveUp, // the capture returns without an image
};

// How long an image is waited for after the abort: some Alpaca servers acknowledge it but never
// flip imageready (issue #7)
const long kPostAbortTimeoutMs = 3000;

// One exposure. The times are ms on any clock that only goes forward.
class Tracker
{
public:
    Step Next(const Requested& requested, long nowMs) const;
    void Aborted(Outcome outcome, long nowMs);
    // Whether the exposure now runs to its own end: a cancel that the camera could not act on
    bool RunsToEnd(const Requested& requested) const;

private:
    bool m_attempted = false;
    Outcome m_outcome = Outcome::Unsupported;
    long m_abortedAtMs = 0;
};
}

#endif
