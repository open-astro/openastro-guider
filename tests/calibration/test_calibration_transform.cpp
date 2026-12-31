// Unit tests for src/calibration_transform.cpp — the camera<->mount coordinate
// transforms extracted from Mount (see calibration_transform.h). The real
// production translation unit links here directly: it has no wx/Mount coupling,
// so it compiles unmodified against the shadow phd.h.
//
// The transforms rotate a vector by the calibration RA-axis angle and negate Dec
// when the calibration found it mirrored. The axes are square on the sky, so a Dec
// angle measured off square changes nothing else (#348). Tests lean on invariants:
//   - the transform preserves length and round-trips exactly, at any camera angle,
//     mirrored or not, however far off square the calibration was;
//   - a pure RA offset has no Dec part and a pure Dec offset no RA part;
//   - a known 90-degree calibration rotates (1,0) to (0,-1);
//   - the documented mountTheta sign flip kicks in for |yAngleError| > pi/2;
//   - the exposed intermediates match hypot()/atan2() of the input.

#include <gtest/gtest.h>

#include "calibration_transform.h"

#include <cmath>

using namespace calibration_transform;

namespace
{

double Rad(double deg)
{
    return deg * M_PI / 180.;
}

} // namespace

TEST(CalibrationTransform, PerfectOrthogonalityPreservesLength)
{
    // yAngleError == 0 -> pure rotation by the calibration angle -> |v| kept.
    const double cal = 0.7; // arbitrary RA-axis angle (radians)
    for (auto v : { XY { 3., 4. }, XY { -5., 12. }, XY { 1., 0. }, XY { 0., -8. } })
    {
        CamToMount r = CameraToMount(v.x, v.y, cal, 0.0);
        EXPECT_NEAR(std::hypot(r.mount.x, r.mount.y), std::hypot(v.x, v.y), 1e-9);
    }
}

TEST(CalibrationTransform, RoundTripsWhenOrthogonal)
{
    // With yAngleError == 0, MountToCamera o CameraToMount == identity.
    const double cal = 1.1;
    for (auto v : { XY { 3., 4. }, XY { -5., 12. }, XY { 7., -2. }, XY { 0.5, 0.25 } })
    {
        CamToMount fwd = CameraToMount(v.x, v.y, cal, 0.0);
        MountToCam back = MountToCamera(fwd.mount.x, fwd.mount.y, cal, 0.0);
        EXPECT_NEAR(back.camera.x, v.x, 1e-9) << "v=(" << v.x << "," << v.y << ")";
        EXPECT_NEAR(back.camera.y, v.y, 1e-9) << "v=(" << v.x << "," << v.y << ")";
    }
}

TEST(CalibrationTransform, KnownNinetyDegreeRotation)
{
    // Camera unit vector +X, calibration angle 90 deg, perfect orthogonality:
    // rotate by -cal -> points to -Y.
    CamToMount r = CameraToMount(1.0, 0.0, M_PI / 2., 0.0);
    EXPECT_NEAR(r.mount.x, 0.0, 1e-12);
    EXPECT_NEAR(r.mount.y, -1.0, 1e-12);
    EXPECT_NEAR(r.hyp, 1.0, 1e-12);
    EXPECT_NEAR(r.cameraTheta, 0.0, 1e-12);
}

TEST(CalibrationTransform, AuditExampleRaOffsetDoesNotLeakIntoDec)
{
    // #348: axes measured at 30 and 126 deg (6 deg off square), a pure RA offset of 10 px read
    // 1.05 px in Dec
    const double x = Rad(30.);
    CamToMount r = CameraToMount(10. * std::cos(x), 10. * std::sin(x), x, YAngleError(x, Rad(126.)));
    EXPECT_NEAR(r.mount.x, 10., 1e-12);
    EXPECT_NEAR(r.mount.y, 0., 1e-12);
}

TEST(CalibrationTransform, CalibrationOffSquareReadsTheTrueAxesAndRoundTrips)
{
    // The sky's Dec axis is square to RA; the calibration measured it skew deg away from there
    for (double xDeg = -180.; xDeg < 180.; xDeg += 15.)
        for (bool mirrored : { false, true })
            for (double skew : { 0., 6., -6., 12., -12. })
            {
                SCOPED_TRACE(testing::Message() << "xAngle " << xDeg << " mirrored " << mirrored << " skew " << skew);
                const double x = Rad(xDeg);
                const double trueY = x + (mirrored ? -M_PI / 2. : M_PI / 2.);
                const double err = YAngleError(x, trueY + Rad(skew));
                EXPECT_EQ(DecMirrored(err), mirrored);

                for (XY m :
                     { XY { 10., 0. }, XY { -10., 0. }, XY { 0., 10. }, XY { 0., -10. }, XY { 7., -3. }, XY { -2., -5. } })
                {
                    const XY cam { m.x * std::cos(x) + m.y * std::cos(trueY), m.x * std::sin(x) + m.y * std::sin(trueY) };
                    const CamToMount fwd = CameraToMount(cam.x, cam.y, x, err);
                    EXPECT_NEAR(fwd.mount.x, m.x, 1e-12);
                    EXPECT_NEAR(fwd.mount.y, m.y, 1e-12);
                    EXPECT_NEAR(fwd.mount.y, std::sin(fwd.yAngle) * fwd.hyp, 1e-12); // the logged angle is the one used

                    const MountToCam back = MountToCamera(fwd.mount.x, fwd.mount.y, x, err);
                    EXPECT_NEAR(back.camera.x, cam.x, 1e-12);
                    EXPECT_NEAR(back.camera.y, cam.y, 1e-12);
                }
            }
}

TEST(CalibrationTransform, BothDirectionsAgreeOnTheDecSideNearParallelAxes)
{
    // |yAngleError| = pi/2 is where the side of Dec changes: both transforms must change there together
    for (double at : { M_PI / 2., -M_PI / 2. })
        for (double off : { -1e-9, 0., 1e-9 })
        {
            const double err = at + off;
            const CamToMount fwd = CameraToMount(3., 4., 0.7, err);
            const CamToMount square = CameraToMount(3., 4., 0.7, 0.);
            EXPECT_NEAR(fwd.mount.y, DecMirrored(err) ? -square.mount.y : square.mount.y, 1e-12) << err;
            const MountToCam back = MountToCamera(fwd.mount.x, fwd.mount.y, 0.7, err);
            EXPECT_NEAR(back.camera.x, 3., 1e-12) << err;
            EXPECT_NEAR(back.camera.y, 4., 1e-12) << err;
        }
    EXPECT_FALSE(DecMirrored(M_PI / 2.));
    EXPECT_TRUE(DecMirrored(M_PI / 2. + 1e-9));
    EXPECT_TRUE(DecMirrored(-M_PI)); // norm_angle's range starts at -pi
}

TEST(CalibrationTransform, YAngleErrorKeepsTheMeasuredAngle)
{
    // The quality check: Mount::yAngle() rebuilds the Dec angle as measured from xAngle and the error
    for (double skew : { 6., -12., 174. })
    {
        const double x = Rad(200.);
        const double err = YAngleError(x, x + M_PI / 2. + Rad(skew));
        EXPECT_NEAR(err, Rad(-skew), 1e-12);
    }
}

TEST(CalibrationTransform, MountToCameraSignFlipsForLargeOrthogonalityError)
{
    // |yAngleError| > pi/2 means the Dec axis was reversed during calibration;
    // MountToCamera negates mountTheta to compensate.
    const double cal = 0.2;
    MountToCam normal = MountToCamera(1.0, 1.0, cal, 0.0);
    MountToCam flipped = MountToCamera(1.0, 1.0, cal, M_PI); // > pi/2

    EXPECT_NEAR(normal.mountTheta, M_PI / 4., 1e-12); // atan2(1,1)
    EXPECT_NEAR(flipped.mountTheta, -M_PI / 4., 1e-12); // sign-flipped
    EXPECT_NEAR(flipped.xAngle, -M_PI / 4. + cal, 1e-12);
}

TEST(CalibrationTransform, ExposedIntermediatesMatchInputGeometry)
{
    CamToMount r = CameraToMount(3.0, 4.0, 0.5, 0.1);
    EXPECT_NEAR(r.hyp, 5.0, 1e-12); // hypot(3,4)
    EXPECT_NEAR(r.cameraTheta, std::atan2(4.0, 3.0), 1e-12);
    EXPECT_NEAR(r.xAngle, r.cameraTheta - 0.5, 1e-12);
    EXPECT_NEAR(r.yAngle, r.xAngle, 1e-12); // 0.1 off square is not a rotation
    EXPECT_NEAR(CameraToMount(3.0, 4.0, 0.5, M_PI - 0.1).yAngle, r.xAngle - M_PI, 1e-12); // mirrored
}

TEST(CalibrationTransform, ZeroVectorMapsToZero)
{
    // atan2(0,0) is implementation-defined; the transform pins angle 0 and
    // returns a zero vector (matching PHD_Point::Angle()).
    CamToMount r = CameraToMount(0.0, 0.0, 0.9, 0.2);
    EXPECT_EQ(r.cameraTheta, 0.0);
    EXPECT_EQ(r.hyp, 0.0);
    EXPECT_EQ(r.mount.x, 0.0);
    EXPECT_EQ(r.mount.y, 0.0);
}

TEST(CalibrationTransform, YAngleErrorIsZeroForOrthogonalAxes)
{
    // xAngle points opposite the West motion; North moves the star at the West motion - pi/2
    double xAngle = 30. * M_PI / 180.;
    EXPECT_NEAR(YAngleError(xAngle, xAngle - M_PI / 2. - M_PI), 0., 1e-12);
    EXPECT_NEAR(YAngleError(xAngle, xAngle + M_PI / 2.), 0., 1e-12);
}

TEST(CalibrationTransform, YAngleErrorIsPiForAMirroredDecAxis)
{
    // North moves the star at the West motion + pi/2
    double xAngle = -135. * M_PI / 180.;
    EXPECT_NEAR(std::fabs(YAngleError(xAngle, xAngle - M_PI / 2.)), M_PI, 1e-12);
}

TEST(CalibrationTransform, YAngleErrorIsNormAngleOfTheOldExpression)
{
    // Mount::SetCalibration's norm_angle(xAngle - yAngle + pi/2), image_math.h's norm() over [-pi, pi)
    for (double x = -M_PI; x < M_PI; x += 0.37)
    {
        for (double y = -M_PI; y < M_PI; y += 0.29)
        {
            double val = x - y + M_PI / 2.;
            double expected = val - floor((val + M_PI) / (2. * M_PI)) * (2. * M_PI);
            double got = YAngleError(x, y);
            EXPECT_NEAR(got, expected, 1e-12) << "x=" << x << " y=" << y;
            EXPECT_GE(got, -M_PI);
            EXPECT_LT(got, M_PI);
        }
    }
}
