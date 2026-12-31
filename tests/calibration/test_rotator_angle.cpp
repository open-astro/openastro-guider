// Unit tests for src/rotator_angle.cpp (#346) and what the angle it reads does to the calibration
// (src/calibration_adjust.cpp).
//
// The guider read the rotator's Alpaca position, which includes the sync offset, so a plate-solve
// sync (Ara's Center and Rotate, 180 deg after a meridian flip) turned the calibration although the
// camera had not moved: 90 deg off stops guiding, 180 deg off runs away in both axes.

#include <gtest/gtest.h>

#include "calibration_adjust.h"
#include "alpaca_errors.h"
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
    int version = 3;
    long versionError = 0;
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

    bool GetInt(const char *property, int *value, long *errorCode) override
    {
        reads.push_back(property);
        *errorCode = versionError;
        *value = versionError ? 0 : version;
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
    PointingInput in;
    in.newRotatorAngle = angle;
    return FinishPointing(cal, in);
}

// A camera on the sky, from first principles: where its x axis points (from North towards East), and whether the view is
// mirrored. Unmirrored, x right and y down, with North up and East left: y is 90 deg from x towards North from
// East. Then a calibration on it, as calibration_run measures one.
struct SkyCamera
{
    double xAxisDeg;
    bool mirrored;

    // the pixel angle (atan2(y, x), radians) of a sky direction, deg from North towards East
    double PixelAngle(double skyDeg) const
    {
        double yAxisDeg = mirrored ? xAxisDeg + 90. : xAxisDeg - 90.;
        auto along = [skyDeg](double axisDeg) { return std::cos((skyDeg - axisDeg) * M_PI / 180.); };
        return std::atan2(along(yAxisDeg), along(xAxisDeg));
    }

    CalibrationRecord Calibrate(int raParity, int decParity, int pierSide) const
    {
        // A guide pulse West moves the scope West when the RA parity is even, and the star the other way in the image:
        // xAngle is the opposite of the star's motion on it, yAngle the star's motion on a North pulse.
        const double NORTH = 0., EAST = 90., SOUTH = 180., WEST = 270.;
        bool scopeWest = raParity == calibration_codec::GUIDE_PARITY_EVEN;
        bool scopeNorth = decParity == calibration_codec::GUIDE_PARITY_EVEN;
        CalibrationRecord cal = CalibratedAt({ 100., RotatorAngleKind::Mechanical });
        cal.xAngle = PixelAngle(scopeWest ? WEST : EAST);
        cal.yAngle = PixelAngle(scopeNorth ? SOUTH : NORTH);
        cal.raGuideParity = raParity;
        cal.decGuideParity = decParity;
        cal.pierSide = pierSide;
        return cal;
    }
};

double AngleError(double a, double b)
{
    return std::fabs(std::remainder(a - b, 2. * M_PI));
}

// Guiding after the rotator, and so the camera, turned by turnDeg
PointingInput Turned(const CalibrationRecord& cal, double turnDeg)
{
    PointingInput in;
    in.cal = cal;
    in.newPierSide = cal.pierSide;
    in.newRotatorAngle = { cal.rotatorAngle.degrees + turnDeg, RotatorAngleKind::Mechanical };
    in.cameraPixelSize = in.profilePixelSize = 3.75;
    return in;
}

const int PARITIES[] = { calibration_codec::GUIDE_PARITY_EVEN, calibration_codec::GUIDE_PARITY_ODD };
const int SIDES[] = { calibration_codec::PIER_SIDE_EAST, calibration_codec::PIER_SIDE_WEST };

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
    for (long error : { AlpacaErrors::kNotImplemented, 400L, 404L })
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
        EXPECT_EQ(rot.Read().kind, RotatorAngleKind::ReadFailed) << error;
        EXPECT_EQ(rot.reads, std::vector<std::string> { "mechanicalposition" }) << error;
    }

    FakeRotator rot;
    rot.mechanicalError = 404;
    rot.positionError = 500;
    EXPECT_EQ(rot.Read().kind, RotatorAngleKind::ReadFailed);
}

TEST(RotatorAngle, TheDriversReverseIsPartOfTheKind)
{
    FakeRotator rot;
    rot.reverse = true;
    EXPECT_EQ(rot.Read().kind, RotatorAngleKind::MechanicalReversed);
    rot.reverseError = AlpacaErrors::kNotImplemented;
    EXPECT_EQ(rot.Read().kind, RotatorAngleKind::Mechanical);
    rot.reverseError = 500;
    EXPECT_EQ(rot.Read().kind, RotatorAngleKind::ReadFailed);
}

// ASCOM Remote passes on the .NET or COM error of a member that an IRotatorV2 driver does not have. The same number can
// be a passing fault of a driver that has it, so the interface version decides.
TEST(RotatorAngle, AnOldDriverBehindAscomRemoteIsReadByItsSkyAngle)
{
    for (long error : { -2146233088L, -2147352570L }) // 0x80131500, 0x80020006
    {
        FakeRotator rot;
        rot.mechanicalError = error;
        rot.version = 2;
        EXPECT_EQ(rot.Read().kind, RotatorAngleKind::Sky);
        rot.version = 3;
        EXPECT_EQ(rot.Read().kind, RotatorAngleKind::ReadFailed);
        rot.version = 2;
        rot.versionError = error; // cannot tell
        EXPECT_EQ(rot.Read().kind, RotatorAngleKind::ReadFailed);
    }
}

TEST(RotatorAngle, NoRotatorAndAFailedReadAreNotKnownAngles)
{
    EXPECT_EQ(RotatorAngle().kind, RotatorAngleKind::None);
    EXPECT_FALSE(RotatorAngle().Known());
    EXPECT_FALSE((RotatorAngle { 0., RotatorAngleKind::ReadFailed }).Known());
    for (RotatorAngleKind kind : { RotatorAngleKind::Sky, RotatorAngleKind::Mechanical, RotatorAngleKind::MechanicalReversed })
        EXPECT_TRUE((RotatorAngle { 0., kind }).Known());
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

TEST(RotatorCalibration, WithTheDriversReverseOnSmallMovesAreLeftOutUntilTheyAddUp)
{
    FakeRotator rot;
    rot.reverse = true;
    PointingInput in;
    in.cal = CalibratedAt(rot.Read());
    in.cameraPixelSize = in.profilePixelSize = 3.75;
    const CalibrationRecord calibrated = in.cal;

    // each guide start goes on with the calibration the one before left
    for (double total : { 0.2, 0.8, 1.4, 1.9 })
    {
        rot.mechanical = 100. + total;
        in.newRotatorAngle = rot.Read();
        PointingResult r = AdjustForPointing(in);
        EXPECT_EQ(r.finish.rotator, RotatorAction::None) << total;
        EXPECT_FALSE(r.calibrationCleared) << total;
        EXPECT_EQ(r.cal.xAngle, calibrated.xAngle) << total;
        EXPECT_EQ(r.cal.rotatorAngle.degrees, 100.) << total; // still measured from the calibration
        in.cal = r.cal;
    }
    rot.mechanical = 102.5;
    in.newRotatorAngle = rot.Read();
    EXPECT_TRUE(AdjustForPointing(in).calibrationCleared);

    // with Reverse off the direction is known, and 0.2 deg is followed
    rot = FakeRotator();
    CalibrationRecord cal = CalibratedAt(rot.Read());
    rot.Turn(0.2);
    EXPECT_EQ(GuideWith(cal, rot.Read()).rotator, RotatorAction::Rotate);
}

TEST(RotatorCalibration, AClearedCalibrationIsNotDecCompensated)
{
    // calibrated at Dec 70, guiding at the equator: both the rate and its Alert would be for a calibration that is gone
    PointingInput in;
    in.newDeclination = 0.;
    in.decCompLimit = 85. * M_PI / 180.;
    CalibrationRecord cal = CalibratedAt({ 100., RotatorAngleKind::Mechanical });
    cal.declination = 70. * M_PI / 180.;
    in.newRotatorAngle = cal.rotatorAngle;
    EXPECT_TRUE(FinishPointing(cal, in).decCompensated);
    EXPECT_TRUE(FinishPointing(cal, in).decComp.alert);

    in.newRotatorAngle.kind = RotatorAngleKind::MechanicalReversed;
    PointingFinish f = FinishPointing(cal, in);
    EXPECT_EQ(f.rotator, RotatorAction::TurnUnknown);
    EXPECT_FALSE(f.decCompensated);
    EXPECT_FALSE(f.decComp.alert);
    EXPECT_EQ(f.xRate, cal.xRate);
}

TEST(RotatorCalibration, AnOldCalibrationStillWorksOnADriverWithOnlyASkyAngle)
{
    FakeRotator rot;
    rot.mechanicalError = AlpacaErrors::kNotImplemented;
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

// ---- Which way a turn goes (#357) ----------------------------------------------------------

TEST(RotatorTurn, TheTurnedCalibrationIsTheOneANewCalibrationWouldMake)
{
    for (bool mirrored : { false, true })
        for (double angle = 0.; angle < 360.; angle += 25.)
            for (int raParity : PARITIES)
                for (int decParity : PARITIES)
                    for (int side : SIDES)
                        for (double turn : { 20., -75., 160. })
                        {
                            CalibrationRecord cal = SkyCamera { angle, mirrored }.Calibrate(raParity, decParity, side);
                            CalibrationRecord want = SkyCamera { angle + turn, mirrored }.Calibrate(raParity, decParity, side);
                            PointingResult r = AdjustForPointing(Turned(cal, turn));
                            SCOPED_TRACE(testing::Message()
                                         << "mirrored " << mirrored << " camera " << angle << " parity " << raParity << "/"
                                         << decParity << " side " << side << " turn " << turn);
                            EXPECT_LT(AngleError(r.cal.xAngle, want.xAngle), 1e-9);
                            EXPECT_LT(AngleError(r.cal.yAngle, want.yAngle), 1e-9);
                        }
}

TEST(RotatorTurn, AMeridianFlipDoesNotChangeTheDirection)
{
    // The flip turns the camera by 180 deg on the sky, and the Dec motor reverses unless the mount corrects it
    for (bool mirrored : { false, true })
        for (int decParity : PARITIES)
            for (int side : SIDES)
                for (bool decFlipRequired : { false, true })
                {
                    CalibrationRecord cal =
                        SkyCamera { 40., mirrored }.Calibrate(calibration_codec::GUIDE_PARITY_EVEN, decParity, side);
                    int otherSide = side == SIDES[0] ? SIDES[1] : SIDES[0];
                    CalibrationRecord want = SkyCamera { 40. + 180. + 20., mirrored }.Calibrate(
                        calibration_codec::GUIDE_PARITY_EVEN, decFlipRequired ? decParity : -decParity, otherSide);
                    PointingInput in = Turned(cal, 20.);
                    in.newPierSide = otherSide;
                    in.decFlipRequired = decFlipRequired;
                    PointingResult r = AdjustForPointing(in);
                    SCOPED_TRACE(testing::Message() << "mirrored " << mirrored << " Dec parity " << decParity << " side "
                                                    << side << " decFlipRequired " << decFlipRequired);
                    ASSERT_TRUE(r.flipped);
                    EXPECT_LT(AngleError(r.cal.xAngle, want.xAngle), 1e-9);
                    EXPECT_LT(AngleError(r.cal.yAngle, want.yAngle), 1e-9);
                    EXPECT_EQ(r.cal.decGuideParity, want.decGuideParity);
                }
}

TEST(RotatorTurn, WithAnUnknownParityTheViewIsTakenAsMirrored)
{
    for (bool mirrored : { false, true })
        for (bool raUnknown : { false, true })
        {
            CalibrationRecord cal = SkyCamera { 40., mirrored }.Calibrate(PARITIES[0], PARITIES[0], SIDES[0]);
            (raUnknown ? cal.raGuideParity : cal.decGuideParity) = calibration_codec::GUIDE_PARITY_UNKNOWN;
            PointingResult r = AdjustForPointing(Turned(cal, 20.));
            EXPECT_LT(AngleError(r.cal.xAngle, cal.xAngle - 20. * M_PI / 180.), 1e-9);
        }
}

TEST(RotatorTurn, ReversedSetByAnOlderVersionTurnsAsItDid)
{
    // it was set because the view is not mirrored: the rotator's angle is negated, and that alone turned it right
    SkyCamera camera { 40., false };
    CalibrationRecord cal = camera.Calibrate(PARITIES[0], PARITIES[0], SIDES[0]);
    CalibrationRecord want = SkyCamera { 60., false }.Calibrate(PARITIES[0], PARITIES[0], SIDES[0]);
    PointingInput in = Turned(cal, -20.); // a turn of +20, read reversed
    in.rotatorDirectionByHand = RotatorDirection::FromProfile(true, false).byHand;
    EXPECT_LT(AngleError(AdjustForPointing(in).cal.xAngle, want.xAngle), 1e-9);

    // set by this version it says only that the rotator counts the other way, whatever the view
    for (bool mirrored : { false, true })
    {
        cal = SkyCamera { 40., mirrored }.Calibrate(PARITIES[0], PARITIES[0], SIDES[0]);
        want = SkyCamera { 20., mirrored }.Calibrate(PARITIES[0], PARITIES[0], SIDES[0]);
        in = Turned(cal, -20.); // the rotator reads +20 as the camera turns by -20
        in.rotatorDirectionByHand = RotatorDirection::FromProfile(true, true).byHand;
        EXPECT_LT(AngleError(AdjustForPointing(in).cal.xAngle, want.xAngle), 1e-9) << mirrored;
    }
}

TEST(RotatorTurn, ChangingReversedEndsTheOldMeaningAndTheSameValueDoesNot)
{
    EXPECT_FALSE(RotatorDirection::FromProfile(false, false).byHand);
    EXPECT_FALSE(RotatorDirection::FromProfile(true, true).byHand);

    RotatorDirection d = RotatorDirection::FromProfile(true, false);
    EXPECT_TRUE(d.byHand);
    EXPECT_FALSE(d.Set(true));
    EXPECT_TRUE(d.byHand);
    EXPECT_TRUE(d.Set(false));
    EXPECT_FALSE(d.byHand);
    EXPECT_TRUE(d.Set(true));
    EXPECT_TRUE(d.reversed);
    EXPECT_FALSE(d.byHand);
}

// "Rotator reversed" negates the angle: 100 reads -100 after it is switched, with the rotator where it was
TEST(RotatorAngle, SwitchingRotatorReversedIsNoTurn)
{
    for (RotatorAngleKind kind : { RotatorAngleKind::Sky, RotatorAngleKind::Mechanical })
        for (bool reversed : { false, true })
        {
            const double degrees = reversed ? -100. : 100.;
            CalibrationRecord cal = CalibratedAt({ degrees, kind, reversed });
            EXPECT_EQ(GuideWith(cal, { -degrees, kind, !reversed }).rotator, RotatorAction::TurnUnknown);
            EXPECT_EQ(GuideWith(cal, { degrees, kind, reversed }).rotator, RotatorAction::None);
            EXPECT_EQ(GuideWith(cal, { degrees + 20., kind, reversed }).rotator, RotatorAction::Rotate);
        }
    // a calibration that does not know the setting is compared by its angle, as before
    CalibrationRecord cal = CalibratedAt({ 100., RotatorAngleKind::Sky });
    EXPECT_EQ(GuideWith(cal, { 120., RotatorAngleKind::Sky, true }).rotator, RotatorAction::Rotate);
}
