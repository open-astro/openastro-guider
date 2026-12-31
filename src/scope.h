/*
 *  scope.h
 *  PHD Guiding
 *
 *  Created by Bret McKee
 *  Copyright (c) 2012 Bret McKee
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
 *    Neither the name of Bret McKee, Dad Dog Development,
 *     Craig Stark, Stark Labs nor the names of its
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

#ifndef SCOPE_H_INCLUDED
#define SCOPE_H_INCLUDED

#include "calibration_run.h"
#include "guide_move_plan.h"

#include <atomic>

#define CALIBRATION_RATE_UNCALIBRATED 123e4

class Scope;

enum DEC_GUIDE_MODE
{
    DEC_NONE = 0,
    DEC_AUTO,
    DEC_NORTH,
    DEC_SOUTH
};

class Scope : public Mount
{
    int m_calibrationDuration;
    int m_maxDecDuration;
    int m_maxRaDuration;
    // atomic: the worker thread reads it during a guide move (MoveAxis, ApplyBacklashComp) while the main thread
    // can set it (set_dec_guide_mode, the Guiding Assistant, the dither-settle override) (#280)
    std::atomic<DEC_GUIDE_MODE> m_decGuideMode;

    int64_t m_limitReachedDeferralTime; // on guide_move_plan::AlertClockS, not the wall clock (#212)
    guide_move_plan::LimitTracker m_raLimitReached;
    guide_move_plan::LimitTracker m_decLimitReached;
    guide_move_plan::LimitAlertThrottle m_limitAlertThrottle; // AlertLimitReached's, one per axis (#164)
    guide_move_plan::DecStartReverse m_decStartReverse; // a guide start's one correction against a N/S-only mode

    // Calibration variables
    int m_calibrationDistance;
    calibration_run::CalibrationRun m_calRun; // the calibration in progress (#142)
    // whether the mount refused the last pulse, manual ones aside: the calibration sends such a pulse again (#349).
    // atomic: MoveAxis sets it on the worker thread
    std::atomic<bool> m_lastPulseRefused { false };

    Calibration m_calibration;
    CalibrationDetails m_calibrationDetails;
    bool m_assumeOrthogonal;

    bool m_calibrationFlipRequiresDecFlip;
    bool m_stopGuidingWhenSlewing;
    Calibration m_prevCalibration;
    CalibrationDetails m_prevCalibrationDetails;
    CalibrationIssueType m_lastCalibrationIssue;

    bool m_useDecCompensation;
    bool m_hasHPEncoders;

public:
    bool m_CalDetailsValidated;
    bool m_bogusGuideRatesFlagged;

protected:
    GUIDE_ALGORITHM DefaultXGuideAlgorithm() const override;
    GUIDE_ALGORITHM DefaultYGuideAlgorithm() const override;

public:
    // Re-read the calibration step, calibration distance and high-res encoders setting from the profile.
    // set_profile_setup changes these while the mount object lives (#117).
    void LoadProfileSetup();
    int GetCalibrationDuration() const; // calibration step size, ms
    bool SetCalibrationDuration(int calibrationDuration);
    int GetCalibrationDistance() const; // calibration distance, px
    bool SetCalibrationDistance(int calibrationDistance);
    int GetMaxDecDuration() const;
    bool SetMaxDecDuration(int maxDecDuration);
    int GetMaxRaDuration() const;
    bool SetMaxRaDuration(int maxRaDuration);
    void DeferPulseLimitAlertCheck() override;
    DEC_GUIDE_MODE GetDecGuideMode() const;
    bool SetDecGuideMode(int decGuideMode);
    // Let a guide start's settle make one Dec correction against a North- or South-only mode (PhdController,
    // guide_move_plan::DecStartReverse); false ends it
    void AllowDecStartReverse(bool allow);

    static wxString DecGuideModeStr(DEC_GUIDE_MODE m);

    wxString GetSettingsSummary() const override;
    wxString CalibrationSettingsSummary() const override;
    wxString GetMountClassName() const override;

    static wxArrayString MountList();
    static Scope *Factory(const wxString& choice);

    Scope();
    virtual ~Scope();

    void SetCalibration(const Calibration& cal) override;
    void SetCalibrationDetails(const CalibrationDetails& calDetails, double xAngle, double yAngle, int binning);
    virtual void FlagCalibrationIssue(const CalibrationDetails& calDetails, CalibrationIssueType issue);
    bool IsCalibrated() const override;
    bool BeginCalibration(const PHD_Point& currentLocation) override;
    bool UpdateCalibrationState(const PHD_Point& currentLocation) override;

    static const double DEC_COMP_LIMIT; // the highest calibration declination that is compensated for
    static const double DEFAULT_MOUNT_GUIDE_SPEED; // Presumptive mount guide speed if no usable mount connection
    void EnableDecCompensation(bool enable);
    bool DecCompensationEnabled() const override;

    bool CalibrationFlipRequiresDecFlip() override;
    bool HasHPEncoders() const override;
    void SetCalibrationFlipRequiresDecFlip(bool val);
    void EnableStopGuidingWhenSlewing(bool enable);
    bool IsStopGuidingWhenSlewingEnabled() const;
    void SetAssumeOrthogonal(bool val);
    bool IsAssumeOrthogonal() const;
    bool ValidGuideRates(double RAGuideRate, double DecGuideRate);

    virtual double GetDeclinationRadians(); // declination in radians, or UNKNOWN_DECLINATION
    virtual bool GetGuideRates(double *pRAGuideRate, double *pDecGuideRate);
    virtual bool GetCoordinates(double *ra, double *dec, double *siderealTime);
    virtual bool GetSiteLatLong(double *latitude, double *longitude);
    virtual bool CanCheckSlewing();
    virtual bool Slewing();
    virtual PierSide SideOfPier();
    virtual bool CanReportPosition(); // Can report RA, Dec, side-of-pier, etc.
    virtual bool CanPulseGuide();

    bool IsDecDrifting() const override;

private:
    // functions with an implemenation in Scope that cannot be over-ridden
    // by a subclass
    MOVE_RESULT MoveAxis(GUIDE_DIRECTION direction, int durationMs, unsigned int moveOptions,
                         MoveResultInfo *moveResultInfo) final;
    MOVE_RESULT MoveAxis(GUIDE_DIRECTION direction, int duration, unsigned int moveOptions) final;
    int CalibrationMoveSize() override;
    void CheckCalibrationDuration(int currDuration);
    int CalibrationTotDistance() override;

    void ClearCalibration() override;
    wxString GetCalibrationStatus(double dX, double dY, double dist, double dist_crit);
    void SanityCheckCalibration(const Calibration& oldCal, const CalibrationDetails& oldDetails);

    void AlertLimitReached(int duration, GuideAxis axis);

    // these MUST be supplied by a subclass
private:
    // *refused: whether the mount certainly did not take the pulse. A move can fail without that: a pulse that ran on
    // past its end, or whose reply was lost, has or may have moved the mount.
    virtual MOVE_RESULT Guide(GUIDE_DIRECTION direction, int durationMs, bool *refused) = 0;
};

inline bool Scope::IsStopGuidingWhenSlewingEnabled() const
{
    return m_stopGuidingWhenSlewing;
}

inline bool Scope::IsAssumeOrthogonal() const
{
    return m_assumeOrthogonal;
}

inline bool Scope::DecCompensationEnabled() const
{
    return m_useDecCompensation;
}

inline int Scope::GetCalibrationDuration() const
{
    return m_calibrationDuration;
}

inline int Scope::GetCalibrationDistance() const
{
    return m_calibrationDistance;
}

inline int Scope::GetMaxDecDuration() const
{
    return m_maxDecDuration;
}

inline int Scope::GetMaxRaDuration() const
{
    return m_maxRaDuration;
}

inline DEC_GUIDE_MODE Scope::GetDecGuideMode() const
{
    return m_decGuideMode;
}

#endif /* SCOPE_H_INCLUDED */
