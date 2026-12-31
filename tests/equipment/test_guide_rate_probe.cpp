// guide_rate_probe.
//
// RC51 2026-12-17: AlpacaBridge answered guideratedeclination with 0x500 ("the mount's
// guide rate (:AG#) could not be read at connect") when the guider connected, and the
// guider stopped asking for the rest of the session, so every calibration logged
// "RA Guide Speed = Unknown" although the bridge served 0.5x sidereal again later.
// The rules live in guide_rate_probe.cpp.

#include <gtest/gtest.h>

#include "alpaca_errors.h"
#include "guide_rate_probe.h"

using AlpacaErrors::MeansUnsupported;
using GuideRateProbe::KeepReading;

TEST(GuideRateProbe, NotImplementedMeansUnsupported)
{
    EXPECT_TRUE(MeansUnsupported(0x400));
    EXPECT_FALSE(KeepReading(false, 0x400));
}

TEST(GuideRateProbe, UnknownMemberMeansUnsupported)
{
    EXPECT_TRUE(MeansUnsupported(400));
    EXPECT_TRUE(MeansUnsupported(404));
    EXPECT_FALSE(KeepReading(false, 404));
}

TEST(GuideRateProbe, DriverErrorAtConnectIsReadAgain)
{
    // AlpacaBridge's 1280 when the mount's guide rate could not be read at its connect
    EXPECT_FALSE(MeansUnsupported(0x500));
    EXPECT_TRUE(KeepReading(false, 0x500));
}

TEST(GuideRateProbe, CoordinatesOfAMountNotHomedYetAreReadAgain)
{
    // AlpacaBridge's 1280 for a Celestron CGX's declination before FindHome ("encoder reference is
    // unknown; run FindHome"): ScopeAlpaca::Connect must not give up on the coordinates for it
    EXPECT_TRUE(KeepReading(false, 1280));
    // a mount with no coordinates at all is still not asked again
    EXPECT_FALSE(KeepReading(false, 1024));
}

TEST(GuideRateProbe, NotConnectedTimeoutAndServerErrorsAreReadAgain)
{
    EXPECT_TRUE(KeepReading(false, 0x407)); // NotConnected
    EXPECT_TRUE(KeepReading(false, 0)); // no response
    EXPECT_TRUE(KeepReading(false, 500)); // HTTP 500
    EXPECT_TRUE(KeepReading(false, 0x401)); // InvalidValue
}

TEST(GuideRateProbe, SuccessfulReadKeepsReading)
{
    EXPECT_TRUE(KeepReading(true, 0));
}
