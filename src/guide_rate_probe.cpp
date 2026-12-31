/*
 *  guide_rate_probe.cpp
 *  PHD Guiding
 *
 *  See guide_rate_probe.h.
 */

#include "guide_rate_probe.h"

#include "alpaca_errors.h"

namespace GuideRateProbe
{
bool KeepReading(bool readOk, long errorCode)
{
    return readOk || !AlpacaErrors::MeansUnsupported(errorCode);
}
} // namespace GuideRateProbe
