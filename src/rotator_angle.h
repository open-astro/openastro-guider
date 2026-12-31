/*
 *  rotator_angle.h
 *  PHD Guiding
 *
 *  Which of a rotator's two angles the guider follows, and how it is read
 *  (#346). wx-free, tested by tests/calibration/test_rotator_angle.cpp.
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

#ifndef ROTATOR_ANGLE_H_INCLUDED
#define ROTATOR_ANGLE_H_INCLUDED

// The values are saved with a calibration. One saved before #346 has none, and holds a sky angle.
enum class RotatorAngleKind
{
    Sky = 0, // Alpaca position: a sync changes it although nothing turns
    Mechanical = 1, // Alpaca mechanicalposition: changes only when the rotator turns
    // mechanicalposition with the driver's Reverse on. position then counts the other way; whether mechanicalposition
    // does too differs between drivers (of AlpacaBridge's, not on a ZWO CAA or an iOptron iFR), so a change of this
    // angle is a turn, but which way is not known.
    MechanicalReversed = 2,
};

// A stored kind, with any value that is not one of the enum's read as Sky
RotatorAngleKind RotatorAngleKindFromInt(int val);

// RotatorAngle::degrees when there is no angle; both can be in a saved calibration
constexpr double ROTATOR_POSITION_UNKNOWN = -888.; // no rotator, or not connected
constexpr double ROTATOR_POSITION_ERROR = -999.; // the read failed

struct RotatorAngle
{
    double degrees = ROTATOR_POSITION_UNKNOWN;
    RotatorAngleKind kind = RotatorAngleKind::Sky;

    // Whether degrees is an angle. Before #346 a failed read was saved as an angle, negated with a reversed rotator.
    bool Known() const;
};

// The "rotator reversed" setting: the rotator's angle grows from sky East towards North.
struct RotatorDirection
{
    bool reversed = false;
    // Reversed was set before the guider told a mirrored guide view from an unmirrored one (#357). It then stood for
    // the rotator and the view together, so the view is not looked at and the calibration turns as it did.
    bool byHand = false;

    // From the profile: the setting, and whether a version that looks at the view wrote it
    static RotatorDirection FromProfile(bool reversed, bool setWithView);

    // A change is made knowing the view, so it ends byHand; the same value again changes nothing. True on a change.
    bool Set(bool val);
};

// Reads the rotator's properties by their Alpaca names; false on failure, errorCode then as AlpacaClient sets it
class RotatorProperties
{
public:
    virtual ~RotatorProperties() = default;
    virtual bool GetDouble(const char *property, double *value, long *errorCode) = 0;
    virtual bool GetBool(const char *property, bool *value, long *errorCode) = 0;
};

// The mechanical angle, or the sky angle of a driver that has no mechanical one. Any other failure is
// ROTATOR_POSITION_ERROR: reading the sky angle then would compare two different kinds of angle.
RotatorAngle ReadRotatorAngle(RotatorProperties& rotator);

#endif // ROTATOR_ANGLE_H_INCLUDED
