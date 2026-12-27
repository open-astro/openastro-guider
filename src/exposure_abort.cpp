/*
 *  exposure_abort.cpp
 *  PHD Guiding
 *
 *  See exposure_abort.h.
 */

#include "exposure_abort.h"

namespace ExposureAbort
{
Step Tracker::Next(const Requested& requested, long nowMs) const
{
    if (requested.terminate)
        return Step::GiveUp;
    if (!requested.stop && !requested.cancel)
        return Step::Wait;
    if (!m_attempted)
        return Step::Abort;
    if (RunsToEnd(requested))
        return Step::Wait;
    if (m_outcome == Outcome::Failed)
        return Step::GiveUp;
    return nowMs - m_abortedAtMs > kPostAbortTimeoutMs ? Step::GiveUp : Step::Wait;
}

void Tracker::Aborted(Outcome outcome, long nowMs)
{
    m_attempted = true;
    m_outcome = outcome;
    m_abortedAtMs = nowMs;
}

bool Tracker::RunsToEnd(const Requested& requested) const
{
    return m_attempted && requested.cancel && !requested.stop && !requested.terminate && m_outcome != Outcome::Acknowledged;
}
}
