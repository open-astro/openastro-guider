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

#include <optional>

// The kinds of angle are saved with a calibration (calibration_codec). One saved before #346 has none, and holds a sky
// angle.
enum class RotatorAngleKind
{
    ReadFailed = -2, // no angle: the read failed
    None = -1, // no angle: no rotator, or not connected
    Sky = 0, // Alpaca position: a sync changes it although nothing turns
    Mechanical = 1, // Alpaca mechanicalposition: changes only when the rotator turns
    // mechanicalposition with the driver's Reverse on. position then counts the other way; whether mechanicalposition
    // does too differs between drivers (of AlpacaBridge's, not on a ZWO CAA or an iOptron iFR), so a change of this
    // angle is a turn, but which way is not known.
    MechanicalReversed = 2,
};

struct RotatorAngle
{
    double degrees = 0.; // meaningful only when Known()
    RotatorAngleKind kind = RotatorAngleKind::None;
    // Whether degrees is negated for the "rotator reversed" setting. Angles read with different settings cannot be
    // compared. Not known for a calibration saved before #346.
    std::optional<bool> reversed = std::nullopt;

    bool Known() const { return kind != RotatorAngleKind::None && kind != RotatorAngleKind::ReadFailed; }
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
    virtual bool GetInt(const char *property, int *value, long *errorCode) = 0;
};

// The mechanical angle, or the sky angle of a driver that has no mechanical one: it says so, or its interface is older
// than MechanicalPosition (ASCOM Remote sends the raw .NET error for a member a driver lacks). Any other failure is
// ReadFailed: reading the sky angle then would compare two different kinds of angle.
RotatorAngle ReadRotatorAngle(RotatorProperties& rotator);

#endif // ROTATOR_ANGLE_H_INCLUDED
