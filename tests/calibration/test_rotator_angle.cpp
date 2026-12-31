// Unit tests for src/rotator_angle.cpp (#346) and what the angle it reads does to the calibration
// (src/calibration_adjust.cpp).
//
// The guider read the rotator's Alpaca position, which includes the sync offset, so a plate-solve
// sync (Ara's Center and Rotate, 180 deg after a meridian flip) turned the calibration although the
// camera had not moved: 90 deg off stops guiding, 180 deg off runs away in both axes.

#include <gtest/gtest.h>

#include "calibration_adjust.h"
#include "guide_rate_probe.h"
#include "rotator_angle.h"

#include <cmath>
#include <string>
#include <vector>

using namespace calibration_adjust;

namespace
{

// A rotator behind an Alpaca server. A property's error is 0 when it answers.
struct FakeRotator : RotatorProperties
{
    double mechanical = 100.;
    double syncOffset = 0.;
    long mechanicalError = 0;
    long positionError = 0;
    bool reverse = false;
    long reverseError = 0;
    std::vector<std::string> reads;

    void Turn(double deg) { mechanical = Wrapped(mechanical + deg); }
    void Sync(double sky) { syncOffset = sky - mechanical; }

    static double Wrapped(double deg) { return deg - 360. * std::floor(deg / 360.); }

    bool GetDouble(const char *property, double *value, long *errorCode) override
    {
        reads.push_back(property);
        bool mech = reads.back() == "mechanicalposition";
        *errorCode = mech ? mechanicalError : positionError;
        *value = mech ? mechanical : Wrapped(mechanical + syncOffset);
        return *errorCode == 0;
    }

    bool GetBool(const char *property, bool *value, long *errorCode) override
    {
        reads.push_back(property);
        *errorCode = reverseError;
        *value = reverse && !reverseError;
        return *errorCode == 0;
    }

    RotatorAngle Read() { return ReadRotatorAngle(*this); }
};

CalibrationRecord CalibratedAt(const RotatorAngle& angle)
{
    CalibrationRecord cal;
    cal.xRate = cal.yRate = 0.004;
    cal.xAngle = 0.5;
    cal.yAngle = 0.5 - M_PI / 2.;
    cal.rotatorAngle = angle;
    cal.isValid = true;
    return cal;
}

PointingFinish GuideWith(const CalibrationRecord& cal, const RotatorAngle& angle)
{
    return FinishPointing(cal, calibration_codec::UNKNOWN_DEC, angle, true, 1.);
}

} // namespace

TEST(RotatorAngle, TheMechanicalAngleIsReadAndPositionIsNot)
{
    FakeRotator rot;
    rot.Sync(10.);
    RotatorAngle a = rot.Read();
    EXPECT_EQ(a.degrees, 100.);
    EXPECT_EQ(a.kind, RotatorAngleKind::Mechanical);
    EXPECT_TRUE(a.Known());
    EXPECT_EQ(rot.reads, (std::vector<std::string> { "mechanicalposition", "reverse" }));
}

TEST(RotatorAngle, PositionIsReadOnlyFromADriverWithoutAMechanicalAngle)
{
    for (long error : { GuideRateProbe::kNotImplemented, 400L, 404L })
    {
        FakeRotator rot;
        rot.mechanicalError = error;
        rot.Sync(10.);
        RotatorAngle a = rot.Read();
        EXPECT_NEAR(a.degrees, 10., 1e-9) << error;
        EXPECT_EQ(a.kind, RotatorAngleKind::Sky) << error;
    }
}

TEST(RotatorAngle, AnotherFailureDoesNotSwitchToPosition)
{
    // HTTP 500 and 503, NotConnected, a driver error
    for (long error : { 500L, 503L, 0x407L, 0x500L })
    {
        FakeRotator rot;
        rot.mechanicalError = error;
        EXPECT_EQ(rot.Read().degrees, ROTATOR_POSITION_ERROR) << error;
        EXPECT_EQ(rot.reads, std::vector<std::string> { "mechanicalposition" }) << error;
    }

    FakeRotator rot;
    rot.mechanicalError = 404;
    rot.positionError = 500;
    EXPECT_EQ(rot.Read().degrees, ROTATOR_POSITION_ERROR);
}

TEST(RotatorAngle, TheDriversReverseIsPartOfTheKind)
{
    FakeRotator rot;
    rot.reverse = true;
    EXPECT_EQ(rot.Read().kind, RotatorAngleKind::MechanicalReversed);
    rot.reverseError = GuideRateProbe::kNotImplemented;
    EXPECT_EQ(rot.Read().kind, RotatorAngleKind::Mechanical);
    rot.reverseError = 500;
    EXPECT_EQ(rot.Read().degrees, ROTATOR_POSITION_ERROR);
}

TEST(RotatorAngle, NoRotatorAndAFailedReadAreNotKnownAngles)
{
    EXPECT_FALSE(RotatorAngle().Known());
    EXPECT_FALSE((RotatorAngle { ROTATOR_POSITION_ERROR, RotatorAngleKind::Sky }).Known());
    // a failed read of a reversed rotator, as versions before #346 saved it
    EXPECT_FALSE((RotatorAngle { -ROTATOR_POSITION_ERROR, RotatorAngleKind::Sky }).Known());
    EXPECT_TRUE((RotatorAngle { -350., RotatorAngleKind::Mechanical }).Known());
    EXPECT_EQ(RotatorAngleKindFromInt(1), RotatorAngleKind::Mechanical);
    EXPECT_EQ(RotatorAngleKindFromInt(2), RotatorAngleKind::MechanicalReversed);
    EXPECT_EQ(RotatorAngleKindFromInt(7), RotatorAngleKind::Sky);
}

TEST(RotatorCalibration, ASyncLeavesTheCalibrationAlone)
{
    for (double sync : { 30., 90., 180., 270. })
    {
        FakeRotator rot;
        CalibrationRecord cal = CalibratedAt(rot.Read());
        rot.Sync(rot.mechanical + sync);
        EXPECT_EQ(GuideWith(cal, rot.Read()).rotator, RotatorAction::None) << sync;
    }
}

TEST(RotatorCalibration, ARealTurnChangesItWhateverTheSync)
{
    for (double turn : { 20., 90., -90., 170. })
        for (double sync : { 0., 90., 180. })
        {
            FakeRotator rot;
            CalibrationRecord cal = CalibratedAt(rot.Read());
            rot.Turn(turn);
            rot.Sync(rot.mechanical + sync);
            PointingFinish f = GuideWith(cal, rot.Read());
            SCOPED_TRACE(testing::Message() << "turn " << turn << " sync " << sync);
            ASSERT_EQ(f.rotator, RotatorAction::Rotate);
            EXPECT_NEAR(f.rotatorDeltaDeg, turn, 1e-9);
            EXPECT_NEAR(std::remainder(f.xAngle - (cal.xAngle - turn * M_PI / 180.), 2. * M_PI), 0., 1e-9);
            EXPECT_NEAR(std::remainder(f.yAngle - (cal.yAngle - turn * M_PI / 180.), 2. * M_PI), 0., 1e-9);
        }
}

TEST(RotatorCalibration, AMoveAcrossZeroIsTheShortWayRound)
{
    CalibrationRecord cal = CalibratedAt({ 359., RotatorAngleKind::Mechanical });
    EXPECT_NEAR(GuideWith(cal, { 1., RotatorAngleKind::Mechanical }).rotatorDeltaDeg, 2., 1e-9);
    cal.rotatorAngle.degrees = 1.;
    EXPECT_NEAR(GuideWith(cal, { 359., RotatorAngleKind::Mechanical }).rotatorDeltaDeg, -2., 1e-9);

    // the same place read on both sides of zero has not moved
    cal.rotatorAngle.degrees = 359.99;
    EXPECT_EQ(GuideWith(cal, { 0.01, RotatorAngleKind::Mechanical }).rotator, RotatorAction::None);
}

TEST(RotatorCalibration, TheOtherKindOfAngleIsNoTurnAndClearsTheCalibration)
{
    // an old saved calibration (sky) on a driver with a mechanical angle, even one that reads the same; and the reverse
    for (double saved : { 10., 100. })
        for (RotatorAngleKind kind : { RotatorAngleKind::Sky, RotatorAngleKind::Mechanical })
        {
            PointingInput in;
            in.cal = CalibratedAt({ saved, kind });
            in.newRotatorAngle = { 100., kind == RotatorAngleKind::Sky ? RotatorAngleKind::Mechanical : RotatorAngleKind::Sky };
            in.cameraPixelSize = in.profilePixelSize = 3.75;
            PointingResult r = AdjustForPointing(in);
            EXPECT_EQ(r.finish.rotator, RotatorAction::TurnUnknown);
            EXPECT_TRUE(r.calibrationCleared);
            EXPECT_EQ(r.cal.xAngle, in.cal.xAngle);
            // the record keeps its kind: saved as it is, a restore of it is not taken for a new calibration
            EXPECT_EQ(r.cal.rotatorAngle.kind, kind);
        }
}

// With the driver's Reverse on, mechanicalposition counts with position or against it, as the driver likes
TEST(RotatorCalibration, WithTheDriversReverseOnATurnClearsTheCalibrationAndASyncDoesNot)
{
    FakeRotator rot;
    rot.reverse = true;
    CalibrationRecord cal = CalibratedAt(rot.Read());
    rot.Sync(280.);
    EXPECT_EQ(GuideWith(cal, rot.Read()).rotator, RotatorAction::None);
    rot.Turn(20.);
    EXPECT_EQ(GuideWith(cal, rot.Read()).rotator, RotatorAction::TurnUnknown);

    // Reverse switched since the calibration: some drivers mirror the mechanical angle then, although nothing turned
    rot = FakeRotator();
    cal = CalibratedAt(rot.Read());
    rot.reverse = true;
    rot.mechanical = 360. - rot.mechanical;
    EXPECT_EQ(GuideWith(cal, rot.Read()).rotator, RotatorAction::TurnUnknown);
}

TEST(RotatorCalibration, AnOldCalibrationStillWorksOnADriverWithOnlyASkyAngle)
{
    FakeRotator rot;
    rot.mechanicalError = GuideRateProbe::kNotImplemented;
    CalibrationRecord cal = CalibratedAt({ 100., RotatorAngleKind::Sky });
    EXPECT_EQ(GuideWith(cal, rot.Read()).rotator, RotatorAction::None);
    rot.Turn(20.);
    EXPECT_EQ(GuideWith(cal, rot.Read()).rotator, RotatorAction::Rotate);
}

TEST(RotatorCalibration, AFailedReadIsNoTurn)
{
    // -999 was taken for an angle: a rotator that did not answer turned the calibration by -999 - 100 deg
    FakeRotator rot;
    CalibrationRecord cal = CalibratedAt(rot.Read());
    rot.mechanicalError = 500;
    EXPECT_EQ(GuideWith(cal, rot.Read()).rotator, RotatorAction::ReadFailed);

    // and a failed read at the calibration is an unknown angle at the next guide start
    cal.rotatorAngle = rot.Read();
    rot.mechanicalError = 0;
    EXPECT_EQ(GuideWith(cal, rot.Read()).rotator, RotatorAction::UnknownAtCalibration);
}
