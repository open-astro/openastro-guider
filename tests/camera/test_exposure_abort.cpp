// How a running exposure ends early (open-astro/openastro-ara#2321, issue #7).
//
// CameraAlpaca::Capture asks ExposureAbort::Tracker what to do each time it
// looks at the interrupt flags while it waits for an image. A stop of the
// worker thread gives up on the camera quickly. cancel_dark_build must not
// leave the camera exposing: an exposure it cannot abort runs to its end.

#include <gtest/gtest.h>

#include "exposure_abort.h"

using ExposureAbort::kPostAbortTimeoutMs;
using ExposureAbort::Outcome;
using ExposureAbort::Requested;
using ExposureAbort::Step;
using ExposureAbort::Tracker;

namespace
{
const Requested kNone;

Requested Stop()
{
    Requested r;
    r.stop = true;
    return r;
}

Requested Terminate()
{
    Requested r;
    r.stop = true;
    r.terminate = true;
    return r;
}

Requested Cancel()
{
    Requested r;
    r.cancel = true;
    return r;
}

const long kTenMinutesMs = 600000;
}

TEST(ExposureAbort, NothingRequestedWaits)
{
    Tracker t;
    EXPECT_EQ(t.Next(kNone, 0), Step::Wait);
    EXPECT_EQ(t.Next(kNone, kTenMinutesMs), Step::Wait);
    EXPECT_FALSE(t.RunsToEnd(kNone));
}

TEST(ExposureAbort, TerminateGivesUpWithoutAnAbort)
{
    Tracker t;
    EXPECT_EQ(t.Next(Terminate(), 0), Step::GiveUp);
}

TEST(ExposureAbort, AskedToEndItAbortsOnce)
{
    for (const Requested& r : { Stop(), Cancel() })
    {
        Tracker t;
        EXPECT_EQ(t.Next(r, 0), Step::Abort);
        t.Aborted(Outcome::Acknowledged, 0);
        EXPECT_EQ(t.Next(r, 1), Step::Wait);
    }
}

TEST(ExposureAbort, AcknowledgedAbortWaitsForTheImageAShortTime)
{
    for (const Requested& r : { Stop(), Cancel() })
    {
        Tracker t;
        t.Aborted(Outcome::Acknowledged, 5000);
        EXPECT_FALSE(t.RunsToEnd(r));
        EXPECT_EQ(t.Next(r, 5000 + kPostAbortTimeoutMs), Step::Wait);
        EXPECT_EQ(t.Next(r, 5000 + kPostAbortTimeoutMs + 1), Step::GiveUp);
    }
}

TEST(ExposureAbort, StopDoesNotWaitForACameraThatCannotAbort)
{
    Tracker failed;
    failed.Aborted(Outcome::Failed, 0);
    EXPECT_EQ(failed.Next(Stop(), 0), Step::GiveUp);

    Tracker unsupported;
    unsupported.Aborted(Outcome::Unsupported, 0);
    EXPECT_EQ(unsupported.Next(Stop(), kPostAbortTimeoutMs), Step::Wait);
    EXPECT_EQ(unsupported.Next(Stop(), kPostAbortTimeoutMs + 1), Step::GiveUp);
}

TEST(ExposureAbort, CancelLetsAnExposureItCannotAbortRunToItsEnd)
{
    for (Outcome outcome : { Outcome::Unsupported, Outcome::Failed })
    {
        Tracker t;
        t.Aborted(outcome, 0);
        EXPECT_TRUE(t.RunsToEnd(Cancel()));
        EXPECT_EQ(t.Next(Cancel(), 0), Step::Wait);
        EXPECT_EQ(t.Next(Cancel(), kTenMinutesMs), Step::Wait);
    }
}

TEST(ExposureAbort, TerminateOrStopEndsACancelThatWaits)
{
    Tracker t;
    t.Aborted(Outcome::Unsupported, 0);
    EXPECT_TRUE(t.RunsToEnd(Cancel()));

    Requested terminated = Cancel();
    terminated.terminate = true;
    EXPECT_FALSE(t.RunsToEnd(terminated));
    EXPECT_EQ(t.Next(terminated, 1), Step::GiveUp);

    Requested stopped = Cancel();
    stopped.stop = true;
    EXPECT_FALSE(t.RunsToEnd(stopped));
    EXPECT_EQ(t.Next(stopped, kPostAbortTimeoutMs + 1), Step::GiveUp);
}
