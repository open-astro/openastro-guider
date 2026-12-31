/*
 *  calibration_adjust.cpp
 *  PHD Guiding
 *
 *  The calibration adjustment on entry to Guiding. See calibration_adjust.h.
 *  A lift of the arithmetic and decisions of Mount::AdjustCalibrationFor-
 *  ScopePointing and Mount::FlipCalibration, in the same order and with the
 *  same expressions.
 *
 *  This source code is distributed under the following "BSD" license
 *  Redistribution and use in source and binary forms, with or without
 *  modification, are permitted provided that the following conditions are met:
 *    Redistributions of source code must retain the above copyright notice,
 *     this list of conditions and the following disclaimer.
 *    Redistributions in binary form must reproduce the above copyright notice,
 *     this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 *    Neither the name of Craig Stark, Stark Labs nor the names of its
 *     contributors may be used to endorse or promote products derived from
 *     this software without specific prior written permission.
 *
 *  THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 *  AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 *  IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 *  ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
 *  LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 *  CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 *  SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 *  INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 *  CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 *  ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 *  POSSIBILITY OF SUCH DAMAGE.
 *
 */

#include "calibration_adjust.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace calibration_adjust
{

using namespace calibration_codec;

namespace
{

    // norm_angle() from image_math.h: norm(val, -pi, pi)
    double NormAngle(double val)
    {
        double const start = -M_PI;
        double const range = M_PI - start;
        double const ofs = val - start;
        return val - std::floor(ofs / range) * range;
    }

    double Radians(double degrees)
    {
        return degrees * M_PI / 180.;
    }

    int OppositeSide(int p)
    {
        switch (p)
        {
        case PIER_SIDE_EAST:
            return PIER_SIDE_WEST;
        case PIER_SIDE_WEST:
            return PIER_SIDE_EAST;
        default:
            return PIER_SIDE_UNKNOWN;
        }
    }

    int OppositeParity(int p)
    {
        switch (p)
        {
        case GUIDE_PARITY_EVEN:
            return GUIDE_PARITY_ODD;
        case GUIDE_PARITY_ODD:
            return GUIDE_PARITY_EVEN;
        default:
            return p;
        }
    }

    // Mount::SetCalibration's effect on m_cal and m_xRate (the parities are never GUIDE_PARITY_UNCHANGED here)
    void Store(CalibrationRecord *mcal, double *xRate, const CalibrationRecord& cal)
    {
        std::string timestamp = mcal->timestamp;
        *mcal = cal;
        mcal->timestamp = timestamp;
        mcal->isValid = true;
        *xRate = cal.xRate;
    }

    // The move from one angle to the other the short way round, -180..180 deg: 359 -> 1 is 2
    double RotatorMoveDeg(const RotatorAngle& from, const RotatorAngle& to)
    {
        return std::remainder(to.degrees - from.degrees, 360.);
    }

    RotatorAction DecideRotator(const RotatorAngle& atCalibration, const RotatorAngle& now)
    {
        if (now.kind == RotatorAngleKind::None)
            return RotatorAction::None;
        if (now.kind == RotatorAngleKind::ReadFailed)
            return RotatorAction::ReadFailed;
        if (!atCalibration.Known())
            return RotatorAction::UnknownAtCalibration;
        const bool settingChanged = atCalibration.reversed && now.reversed != atCalibration.reversed;
        if (now.kind != atCalibration.kind || settingChanged)
            return RotatorAction::TurnUnknown;
        double move = std::fabs(RotatorMoveDeg(atCalibration, now));
        if (now.kind == RotatorAngleKind::MechanicalReversed)
            return move > ROTATOR_UNKNOWN_DIRECTION_TOLERANCE_DEG ? RotatorAction::TurnUnknown : RotatorAction::None;
        return move > ROTATOR_TOLERANCE_DEG ? RotatorAction::Rotate : RotatorAction::None;
    }

    // What a rotator move is multiplied by before it is taken off the calibration's angles (#357): +1 when the
    // guide view is mirrored, -1 when it is not.
    //
    // A rotator angle grows from sky North towards East, so a move of da turns the camera by da that way, and the
    // sky's directions turn by da the other way in the image. In pixel angles (x right, y down) East is at North + 90
    // deg in a mirrored view and at North - 90 deg in an unmirrored one: the angles change by -da or by +da.
    //
    // Which of the two it is comes from the calibration. A pulse that moves the scope one way moves the star the other
    // way in the image. An even RA parity means a West pulse moves the scope West and so the star East; xAngle is the
    // opposite of the star's motion, West (with an odd parity, East). An even Dec parity means a North pulse moves the
    // star South; yAngle is that motion, South (odd: North). So with equal parities xAngle - yAngle is the angle from
    // South to West, or from North to East, which is the same: +90 deg in a mirrored view and -90 in an unmirrored
    // one, and YAngleError, xAngle - yAngle + 90, is 180 or 0. With different parities one of the two axes is
    // reversed, and it is 0 or 180. The pier side takes no part: a meridian flip turns the camera by 180 deg, which
    // mirrors nothing, and what it does to the Dec motor changes the Dec parity and YAngleError together
    // (FlipCalibrationData).
    //
    // A parity is unknown when the mount does not report its position (or with no Dec guiding). Then the view is
    // taken as mirrored, as an off-axis guider's one prism makes it and as every version before did.
    double RotatorTurnSign(const CalibrationRecord& cal)
    {
        if (cal.raGuideParity == GUIDE_PARITY_UNKNOWN || cal.decGuideParity == GUIDE_PARITY_UNKNOWN)
            return 1.;
        bool decAxisMirrored = calibration_transform::DecMirrored(calibration_transform::YAngleError(cal.xAngle, cal.yAngle));
        bool viewMirrored = decAxisMirrored == (cal.raGuideParity == cal.decGuideParity);
        return viewMirrored ? 1. : -1.;
    }

} // namespace

bool GuideSpeedsChanged(double calRa, double calDec, double curRa, double curDec)
{
    return std::fabs(1.0 - curRa / calRa) > GUIDE_SPEED_TOLERANCE || std::fabs(1.0 - curDec / calDec) > GUIDE_SPEED_TOLERANCE;
}

bool CalibrationLacksPierSide(int newPierSide, int calPierSide)
{
    return newPierSide != PIER_SIDE_UNKNOWN && calPierSide == PIER_SIDE_UNKNOWN;
}

bool IsOppositeSide(int a, int b)
{
    return (a == PIER_SIDE_EAST && b == PIER_SIDE_WEST) || (a == PIER_SIDE_WEST && b == PIER_SIDE_EAST);
}

BinningChange AdjustForBinning(const CalibrationRecord& cal, unsigned short binning)
{
    BinningChange bc;
    bc.xRate = cal.xRate;
    bc.yRate = cal.yRate;
    if (binning != cal.binning && cal.isValid)
    {
        bc.apply = true;
        // in floating point: an integer division of the two unsigned shorts made 2 -> 3 a factor of 1, and
        // the image scale change went unseen (#252)
        bc.scaleFactor = (double) binning / (double) cal.binning;
        double adj = (double) cal.binning / (double) binning;
        bc.xRate *= adj;
        bc.yRate *= adj;
    }
    return bc;
}

FlippedCalibration FlipCalibrationData(double origX, double origY, int pierSide, int decGuideParity, bool decFlipRequired)
{
    double newX = origX + M_PI;
    double newY = origY;

    if (decFlipRequired)
    {
        newY += M_PI;
    }

    FlippedCalibration f;
    f.xAngle = NormAngle(newX);
    f.yAngle = NormAngle(newY);
    f.pierSide = OppositeSide(pierSide);
    // Dec polarity changes when pier side changes, i.e. if Guide(NORTH) moves the star north on one side,
    // then Guide(NORTH) will move the star south on the other side of the pier.
    // For mounts with CalibrationFlipRequiresDecFlip, the parity does not change after the flip.
    f.decGuideParity = decFlipRequired ? decGuideParity : OppositeParity(decGuideParity);
    return f;
}

PointingPlan PlanPointing(const PointingInput& in)
{
    PointingPlan plan;

    if (in.compareGuideSpeeds)
        plan.guideSpeedsChanged =
            GuideSpeedsChanged(in.calRaGuideSpeed, in.calDecGuideSpeed, in.raGuideSpeed, in.decGuideSpeed);

    plan.lacksPierSide = CalibrationLacksPierSide(in.newPierSide, in.cal.pierSide);

    // Compensate for binning or pixel size changes
    double scaleAdjustment = 1.0;
    if (std::fabs(in.cameraPixelSize - in.profilePixelSize) >= PIXEL_SIZE_TOLERANCE)
    {
        plan.pixelSizeChanged = true;
        scaleAdjustment = in.cameraPixelSize / in.profilePixelSize;
    }

    plan.binning = AdjustForBinning(in.cal, in.binning);
    if (plan.binning.apply)
        scaleAdjustment *= plan.binning.scaleFactor;

    plan.scaleAdjustment = scaleAdjustment;
    plan.imageScaleChanged = std::fabs(scaleAdjustment - 1.0) >= IMAGE_SCALE_TOLERANCE;

    // the binning change keeps the pier side, so this is the side the flip sees
    plan.flip = IsOppositeSide(in.newPierSide, in.cal.pierSide);

    return plan;
}

PointingFinish FinishPointing(const CalibrationRecord& cal, const PointingInput& in)
{
    PointingFinish f;
    f.xRate = cal.xRate;

    f.rotator = DecideRotator(cal.rotatorAngle, in.newRotatorAngle);
    if (f.rotator == RotatorAction::TurnUnknown)
        return f; // the calibration is cleared: nothing is left to compensate
    if (f.rotator == RotatorAction::Rotate)
    {
        f.rotatorDeltaDeg = RotatorMoveDeg(cal.rotatorAngle, in.newRotatorAngle);
        double da = Radians(f.rotatorDeltaDeg) * (in.rotatorDirectionByHand ? 1. : RotatorTurnSign(cal));
        f.xAngle = NormAngle(cal.xAngle - da);
        f.yAngle = NormAngle(cal.yAngle - da);
    }

    // compensate RA guide rate for declination if the declination changed and we know both the
    // calibration declination and the current declination (#157)
    std::optional<double> calDec;
    std::optional<double> nowDec;
    if (cal.declination != UNKNOWN_DEC)
        calDec = cal.declination;
    if (in.newDeclination != UNKNOWN_DEC)
        nowDec = in.newDeclination;

    f.decComp = calibration_transform::DecideDecComp(calDec, nowDec, in.decCompLimit);
    f.clampedDeclination = in.newDeclination;
    if (f.decComp.compensate && in.decCompEnabled)
    {
        // Don't do a full dec comp too close to pole - xRate will become a huge number and will cause problems downstream
        f.clampedDeclination = std::max(Radians(-89.0), std::min(Radians(89.0), in.newDeclination));
        f.xRate = calibration_transform::CompensatedRaRate(cal.xRate, cal.declination, f.clampedDeclination);
        f.decCompensated = true;
    }

    return f;
}

PointingResult AdjustForPointing(const PointingInput& in, bool calibratedAtFlip)
{
    PointingResult r;
    r.cal = in.cal;
    r.xRate = in.xRate;

    r.plan = PlanPointing(in);

    if (r.plan.binning.apply)
    {
        CalibrationRecord cal(r.cal);
        cal.xRate = r.plan.binning.xRate;
        cal.yRate = r.plan.binning.yRate;
        cal.binning = in.binning;
        Store(&r.cal, &r.xRate, cal);
    }

    if (r.plan.flip && calibratedAtFlip)
    {
        // Mount::xAngle() and yAngle(): yAngle() is rebuilt from the stored yAngleError
        double origX = r.cal.xAngle;
        double origY = NormAngle(r.cal.xAngle - calibration_transform::YAngleError(r.cal.xAngle, r.cal.yAngle) + M_PI / 2.);
        FlippedCalibration f = FlipCalibrationData(origX, origY, r.cal.pierSide, r.cal.decGuideParity, in.decFlipRequired);
        CalibrationRecord cal(r.cal);
        cal.xAngle = f.xAngle;
        cal.yAngle = f.yAngle;
        cal.pierSide = f.pierSide;
        cal.decGuideParity = f.decGuideParity;
        Store(&r.cal, &r.xRate, cal);
        r.flipped = true;
    }

    r.finish = FinishPointing(r.cal, in);

    switch (r.finish.rotator)
    {
    case RotatorAction::None:
    case RotatorAction::ReadFailed:
        break;
    case RotatorAction::TurnUnknown:
        r.calibrationCleared = true;
        break;
    case RotatorAction::UnknownAtCalibration:
        r.cal.rotatorAngle = in.newRotatorAngle;
        break;
    case RotatorAction::Rotate:
    {
        CalibrationRecord cal(r.cal);
        cal.xAngle = r.finish.xAngle;
        cal.yAngle = r.finish.yAngle;
        cal.rotatorAngle = in.newRotatorAngle;
        Store(&r.cal, &r.xRate, cal);
        break;
    }
    }

    r.xRate = r.finish.xRate;

    return r;
}

} // namespace calibration_adjust
