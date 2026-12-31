/*
 *  rotator_angle.cpp
 *  PHD Guiding
 *
 *  Which of a rotator's two angles the guider follows. See rotator_angle.h.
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

#include "rotator_angle.h"

#include "alpaca_errors.h"

RotatorDirection RotatorDirection::FromProfile(bool reversed, bool setWithView)
{
    return { reversed, reversed && !setWithView };
}

bool RotatorDirection::Set(bool val)
{
    if (val == reversed)
        return false;
    *this = { val, false };
    return true;
}

// Whether a rotator that failed to give mechanicalposition has none. ASCOM Remote passes on the error of a member that
// the driver does not have as its raw HRESULT, which is negative; a driver that has it can fail that way too, so then
// the version of its interface decides.
static bool HasNoMechanicalAngle(RotatorProperties& rotator, long errorCode)
{
    constexpr int FIRST_VERSION_WITH_IT = 3; // IRotatorV3
    int version = 0;
    return AlpacaErrors::MeansUnsupported(errorCode) ||
        (errorCode < 0 && rotator.GetInt("interfaceversion", &version, &errorCode) && version > 0 &&
         version < FIRST_VERSION_WITH_IT);
}

RotatorAngle ReadRotatorAngle(RotatorProperties& rotator)
{
    const RotatorAngle failed { 0., RotatorAngleKind::ReadFailed };
    double degrees = 0.;
    long errorCode = 0;

    if (!rotator.GetDouble("mechanicalposition", &degrees, &errorCode))
    {
        if (HasNoMechanicalAngle(rotator, errorCode) && rotator.GetDouble("position", &degrees, &errorCode))
            return { degrees, RotatorAngleKind::Sky };
        return failed;
    }

    bool reversed = false; // and stays so on a driver that has no Reverse
    if (!rotator.GetBool("reverse", &reversed, &errorCode) && !AlpacaErrors::MeansUnsupported(errorCode))
        return failed;
    return { degrees, reversed ? RotatorAngleKind::MechanicalReversed : RotatorAngleKind::Mechanical };
}
