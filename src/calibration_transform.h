/*
 *  calibration_transform.h
 *  PHD Guiding
 *
 *  Pure calibration coordinate-transform math, factored out of Mount so it can
 *  be unit tested without wxWidgets, a Mount instance, or a live scope.
 *
 *  These convert between camera pixel vectors and mount (RA/Dec) vectors using
 *  the calibration's RA-axis angle (xAngle) and which side of it Dec is on. The
 *  RA and Dec axes are square on the sky, so Dec is taken exactly square to RA:
 *  the measured axis-orthogonality error (yAngleError) says only whether Dec is
 *  mirrored, and how far it is from 0 or pi is the error of the calibration, not
 *  an angle to correct for (#348). Everything here is a free function over plain numbers:
 *  no wxWidgets, no PHD_Point (point.h also declares ShiftPoint, which pulls in
 *  wxLongLong), no member state, no logging. Mount::Transform* read their
 *  members, call these, and keep the validity checks + Debug logging.
 *
 *  DecideDecComp and CompensatedRaRate are the Dec compensation of the RA rate
 *  that Mount::AdjustCalibrationForScopePointing applies on every entry to
 *  Guiding (#157); Mount keeps the alert, the Dec comp setting and the logging.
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

#ifndef CALIBRATION_TRANSFORM_H_INCLUDED
#define CALIBRATION_TRANSFORM_H_INCLUDED

#include <optional>

namespace calibration_transform
{

struct XY
{
    double x = 0.;
    double y = 0.;
};

// Result of CameraToMount, including the intermediates Mount::Transform* logs.
struct CamToMount
{
    XY mount; // the transformed mount vector
    double hyp = 0.; // vector length (preserved by the rotation)
    double cameraTheta = 0.; // input vector angle (radians)
    double xAngle = 0.; // cameraTheta - calXAngle
    double yAngle = 0.; // the angle whose sine is the Dec part: xAngle, or xAngle - pi when Dec is mirrored
};

// Result of MountToCamera, including the intermediates Mount::Transform* logs.
struct MountToCam
{
    XY camera; // the transformed camera vector
    double hyp = 0.;
    double mountTheta = 0.; // input vector angle (radians), possibly sign-flipped
    double xAngle = 0.; // mountTheta + calXAngle
};

// Whether a calibration with this axis-orthogonality error has a mirrored Dec axis: the error is
// nearer to +-pi than to 0. At pi/2 the two measured axes are parallel and either answer is a
// guess; Scope::SanityCheckCalibration alerts long before that (over 12.5 deg off square).
bool DecMirrored(double yAngleError);

// Camera pixel vector -> mount vector: a rotation by the calibration RA-axis angle calXAngle,
// with Dec negated when DecMirrored(yAngleError). Used by
// Mount::TransformCameraCoordinatesToMountCoordinates.
CamToMount CameraToMount(double camX, double camY, double calXAngle, double yAngleError);

// Mount vector -> camera pixel vector, the exact inverse of CameraToMount (mountTheta changes
// sign when DecMirrored(yAngleError)). Used by
// Mount::TransformMountCoordinatesToCameraCoordinates.
MountToCam MountToCamera(double mountX, double mountY, double calXAngle, double yAngleError);

// The axis-orthogonality error of a calibration, norm_angle(xAngle - yAngle + pi/2): about 0
// when a North pulse moves the star at the angle of a West pulse's motion minus pi/2, about pi
// when the Dec axis is mirrored. Mount::SetCalibration stores it as m_yAngleError, from which
// Mount::yAngle() gives back the Dec angle as measured.
double YAngleError(double calXAngle, double calYAngle);

// What Mount::AdjustCalibrationForScopePointing does with the RA rate when guiding starts (#157).
struct DecComp
{
    bool compensate = false; // scale the RA rate by cos(Dec now) / cos(calibration Dec), when Dec comp is enabled
    bool alert = false; // calibrated far from the equator and the RA rate has changed: ask for a new calibration
};

// A Dec reading within this of the calibration Dec has not moved: 72", above one 1' step of a
// low-precision LX200 Dec and the arc-second rounding of ASCOM and Alpaca drivers. Ignoring a
// smaller change alters the RA rate by tan(Dec) * 0.02 deg: 0.06% at Dec 60, 0.4% at Dec 85.
constexpr double DEC_COMP_MIN_MOVE_DEG = 0.02;

// A calibration made above this Dec is far from the equator: the alert asks for a new one after a
// move, compensated or not, since cos(calibration Dec) magnifies any error of the calibration and
// of the Dec reading. Calibration's check of the two axis rates against cos(Dec) stops here too.
constexpr double DEC_COMP_ALERT_DEG = 60.;

// The alert asks for a new calibration only when the move changed the RA rate by more than this fraction,
// |cos(Dec now) / cos(calibration Dec) - 1|: the 5% the same function allows a mount guide
// speed to drift from the calibration's before it alerts. At Dec 80 that is a move of about 0.5 deg.
constexpr double DEC_COMP_RATE_TOLERANCE = 0.05;

// Decides the Dec compensation for a calibration made at calDecRad, guiding at newDecRad
// (radians; nullopt or non-finite when unknown) with the Dec comp limit compLimitRad
// (Scope::DEC_COMP_LIMIT). An unknown Dec, or one that moved no more than DEC_COMP_MIN_MOVE_DEG,
// is neither. Otherwise a calibration within the limit is compensated, and one made above
// DEC_COMP_ALERT_DEG, within the limit or not, alerts when the RA rate changed by more than
// DEC_COMP_RATE_TOLERANCE (#357).
DecComp DecideDecComp(std::optional<double> calDecRad, std::optional<double> newDecRad, double compLimitRad);

// The RA rate for guiding at newDecRad from a calibration of calXRate at calDecRad:
// calXRate / cos(calDecRad) * cos(newDecRad), with newDecRad held within +-89 deg so the rate
// does not grow huge near the pole.
double CompensatedRaRate(double calXRate, double calDecRad, double newDecRad);

} // namespace calibration_transform

#endif // CALIBRATION_TRANSFORM_H_INCLUDED
