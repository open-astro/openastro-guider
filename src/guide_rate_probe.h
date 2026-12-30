/*
 *  guide_rate_probe.h
 *  PHD Guiding
 *
 *  Whether ScopeAlpaca keeps reading the mount's guide rates after a failed
 *  read. A mount that does not implement GuideRateRightAscension /
 *  GuideRateDeclination is never asked again; any other failure (AlpacaBridge
 *  answering 0x500 because it could not read the rate from the mount at its
 *  own connect, a timeout, the server restarting) is read again on the next
 *  call, so one failed read at connect no longer leaves the guide speed
 *  Unknown for the whole session. ScopeAlpaca::Connect decides the same way
 *  whether the mount can report its coordinates: a mount that has not been
 *  homed yet answers 0x500 and reports them later. Kept free of wx so it can
 *  be unit tested (tests/equipment/test_guide_rate_probe.cpp).
 */

#ifndef GUIDE_RATE_PROBE_H_INCLUDED
#define GUIDE_RATE_PROBE_H_INCLUDED

namespace GuideRateProbe
{
// ASCOM NotImplementedException (0x400)
const long kNotImplemented = 0x400;

// Whether a failed read means the mount never reports the value (a guide rate or a coordinate).
// errorCode is AlpacaClient::GetDouble's: the Alpaca ErrorNumber, the HTTP status,
// or 0 when no response came. NotImplemented (0x400) and HTTP 400 / 404 (the server
// does not know the member) do; every other failure may clear and does not.
bool MeansUnsupported(long errorCode);

// Whether to read the value on later calls after a read that succeeded
// (readOk) or failed with errorCode.
bool KeepReading(bool readOk, long errorCode);
} // namespace GuideRateProbe

#endif
