/*
 *  guide_rate_probe.cpp
 *  PHD Guiding
 *
 *  See guide_rate_probe.h.
 */

#include "guide_rate_probe.h"

namespace GuideRateProbe
{
bool MeansUnsupported(long errorCode)
{
    return errorCode == kNotImplemented || errorCode == 400 || errorCode == 404;
}

bool KeepReading(bool readOk, long errorCode)
{
    return readOk || !MeansUnsupported(errorCode);
}
} // namespace GuideRateProbe
