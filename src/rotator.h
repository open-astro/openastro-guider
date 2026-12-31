/*
 *  rotator.h
 *  PHD Guiding
 *
 *  Created by Andy Galasso
 *  Copyright (c) 2015 Andy Galasso
 *  All rights reserved.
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

#ifndef ROTATOR_INCLUDED
#define ROTATOR_INCLUDED

#include "rotator_angle.h"

class Rotator
{
    bool m_connected;
    RotatorDirection m_direction;

public:
    static wxArrayString RotatorList();
    static Rotator *Factory(const wxString& choice);

    // the connected rotator's angle, negated when it is reversed; not Known() with no rotator or a failed read
    static RotatorAngle RotatorPosition();

    Rotator();
    virtual ~Rotator();

    virtual bool Connect();
    virtual bool Disconnect();
    virtual bool IsConnected() const;

    // get the display name of the rotator device
    virtual wxString Name() const = 0;

    // get the rotator angle, RotatorAngleKind::ReadFailed in case of error
    virtual RotatorAngle Position() const = 0;

    bool IsReversed() const;
    // RotatorDirection::byHand of the selected rotator, false with none
    static bool DirectionByHand();
    void SetReversed(bool val);
};

extern Rotator *pRotator;

inline RotatorAngle Rotator::RotatorPosition()
{
    if (!pRotator || !pRotator->IsConnected())
        return RotatorAngle();
    RotatorAngle angle = pRotator->Position();
    angle.reversed = pRotator->IsReversed();
    if (pRotator->IsReversed() && angle.Known())
        angle.degrees = -angle.degrees;
    return angle;
}

inline bool Rotator::IsReversed() const
{
    return m_direction.reversed;
}

inline bool Rotator::DirectionByHand()
{
    return pRotator && pRotator->m_direction.byHand;
}

#endif
