/*
 *  guiding_assistant_math.cpp
 *  PHD Guiding
 *
 *  Measurement statistics and recommendation logic for the Guiding
 *  Assistant; see guiding_assistant_math.h.
 *
 *  This source code is distributed under the following "BSD" license
 *  Redistribution and use in source and binary forms, with or without
 *  modification, are permitted provided that the following conditions are met:
 *    Redistributions of source code must retain the above copyright notice,
 *     this list of conditions and the following disclaimer.
 *    Redistributions in binary form must reproduce the above copyright notice,
 *     this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 *    Neither the name of openphdguiding.org nor the names of its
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

#include "guiding_assistant_math.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>

namespace ga_math
{

double FiniteOrZero(double v)
{
    return std::isfinite(v) ? v : 0.0;
}

static const double MAX_SAMPLE_GAP = 30.; // seconds; samples further apart than this do not follow on each other

static bool FollowsOn(double prevTime, double time)
{
    return time >= prevTime && time - prevTime <= MAX_SAMPLE_GAP;
}

void SeeingRms::AddSample(double time, double pos)
{
    if (m_held > 0 && !FollowsOn(m_time[m_held - 1], time))
        m_held = 0;
    if (m_held < 2)
    {
        m_time[m_held] = time;
        m_pos[m_held] = pos;
        ++m_held;
        return;
    }
    double const span = time - m_time[0];
    if (span > 0.)
    {
        // The middle sample against the line through the other two. With noise sigma on each sample the difference has
        // sigma^2 * (1 + w0^2 + w1^2), 1.5 sigma^2 when they are evenly spaced
        double const w1 = (m_time[1] - m_time[0]) / span;
        double const w0 = 1. - w1;
        double const diff = m_pos[1] - (w0 * m_pos[0] + w1 * pos);
        m_sumSq += diff * diff / (1. + w0 * w0 + w1 * w1);
        ++m_count;
    }
    m_time[0] = m_time[1];
    m_pos[0] = m_pos[1];
    m_time[1] = time;
    m_pos[1] = pos;
}

double SeeingRms::Rms() const
{
    return m_count ? sqrt(m_sumSq / m_count) : 0.;
}

Accumulator::Accumulator()
{
    Reset(1.0);
}

void Accumulator::Reset(double exposureSecs)
{
    double lp_cutoff = std::max(6.0, 3.0 * exposureSecs);

    m_lpfRAStats.ClearAll();
    m_raSeeing.Reset();
    m_decSeeing.Reset();
    m_decAxisStats.ClearAll();
    m_raAxisStats.ClearAll();
    m_raWindow.ClearAll();
    m_raLPF = LowPassFilter(lp_cutoff, exposureSecs);
    m_startTime = 0.0;
    m_startRa = m_lastRa = 0.0;
    m_lastTime = 0.0;
    m_maxRateRA = 0.0;
    m_maxRateSpan = 0.0;
    m_maxRateCount = 0;
    m_sumSNR = m_sumMass = 0.0;
}

void Accumulator::AddSample(const Sample& s)
{
    bool const first = Count() == 0;
    if (first)
    {
        m_startTime = s.time;
        m_startRa = s.ra;
    }
    double const time = s.time - m_startTime;
    m_lpfRAStats.AddValue(m_raLPF.AddValue(s.ra));
    m_raSeeing.AddSample(time, s.ra);
    m_decSeeing.AddSample(time, s.dec);
    m_decAxisStats.AddGuideInfo(time, s.dec, 0);
    m_raAxisStats.AddGuideInfo(time, s.ra, 0);

    // The fastest RA movement: the steepest line through a minute of samples. From one sample to the next it is mostly
    // seeing (#354). Until there is a full minute, the longest stretch so far gives the rate.
    if (!first && !FollowsOn(m_lastTime, s.time))
        m_raWindow.ClearAll();
    m_raWindow.AddGuideInfo(time, s.ra, 0);
    while (time - m_raWindow.GetEntry(0).DeltaTime > RATE_WINDOW)
        m_raWindow.RemoveOldestEntry();
    double const span = time - m_raWindow.GetEntry(0).DeltaTime;
    if (m_raWindow.GetCount() > 2 && span > 0.)
    {
        double slope, intcpt;
        m_raWindow.GetLinearFitResults(&slope, &intcpt);
        double const rate = FiniteOrZero(fabs(slope));
        bool const full = span >= FULL_RATE_WINDOW;
        bool const hadFull = MaxRaRateMeasured();
        if (full && hadFull ? rate > m_maxRateRA : span > m_maxRateSpan)
        {
            m_maxRateRA = rate;
            m_maxRateSpan = span;
            m_maxRateCount = m_raWindow.GetCount();
        }
    }

    m_lastTime = s.time;
    m_lastRa = s.ra;
    m_sumSNR += s.snr;
    m_sumMass += s.mass;
}

unsigned int Accumulator::Count() const
{
    return m_lpfRAStats.GetCount();
}

double Accumulator::RaHighFreqRms() const
{
    return m_raSeeing.Rms();
}

double Accumulator::DecHighFreqRms() const
{
    return m_decSeeing.Rms();
}

double Accumulator::TotalHighFreqRms() const
{
    return hypot(RaHighFreqRms(), DecHighFreqRms());
}

double Accumulator::RaPeak() const
{
    return m_raAxisStats.GetMaxDelta();
}

double Accumulator::DecPeak() const
{
    return m_decAxisStats.GetMaxDelta();
}

double Accumulator::RaPeakToPeak() const
{
    if (Count() == 0)
        return 0.0;
    return m_lpfRAStats.GetMaximum() - m_lpfRAStats.GetMinimum();
}

double Accumulator::RaDriftPxPerMin(double elapsedSecs) const
{
    // Raw net displacement; can't smooth this one reliably
    if (Count() == 0 || elapsedSecs <= 0.0)
        return 0.0;
    return (m_lastRa - m_startRa) / elapsedSecs * 60.0;
}

double Accumulator::MaxRaRatePxPerSec() const
{
    return m_maxRateRA;
}

bool Accumulator::MaxRaRateSignificant() const
{
    // The standard error of the slope of a line through evenly spaced samples. The rate is the largest of hundreds of
    // slopes, so a mount without drift gets to four times that in 1 of 90 runs of 10 minutes. With a minute of
    // samples, a rate below five times that limits the exposure to 10 s or more, longer than any recommended here.
    if (m_maxRateCount < 3)
        return false;
    double const slopeError = RaHighFreqRms() * sqrt(12. / m_maxRateCount) / m_maxRateSpan;
    return m_maxRateRA > 5. * slopeError;
}

bool Accumulator::MaxRaRateMeasured() const
{
    return m_maxRateSpan >= FULL_RATE_WINDOW;
}

double Accumulator::DecDriftPxPerMin() const
{
    if (m_decAxisStats.GetCount() < 2)
        return 0.0;
    // Samples that all share one time give a 0/0 fit
    double slope, intcpt;
    m_decAxisStats.GetLinearFitResults(&slope, &intcpt);
    return FiniteOrZero(60.0 * slope);
}

double Accumulator::AvgSnr() const
{
    unsigned int n = Count();
    return n ? m_sumSNR / n : 0.0;
}

double Accumulator::AvgMass() const
{
    unsigned int n = Count();
    return n ? m_sumMass / n : 0.0;
}

double PolarAlignErrorArcmin(double decDriftPxPerMin, double pxScale)
{
    // A pole off by 1 arc-min moves a star in Dec by up to 60 arc-sec * 2 pi per sidereal day (1436.07 min), at every
    // declination: 0.26252 arc-sec/min, the inverse of this
    const double ARCMIN_PER_ARCSEC_PER_MIN = 3.8093;
    return FiniteOrZero(ARCMIN_PER_ARCSEC_PER_MIN * fabs(decDriftPxPerMin) * pxScale);
}

// The scatter of the samples in one window about their linear fit, or about their mean when there is no fit (all at one
// time: NaN). The fit's scatter is never the larger one otherwise.
static double WindowScatter(const AxisStats& window)
{
    double slope;
    double intcpt;
    double correctedRMS;
    double simpleSigma = window.GetSigma();
    window.GetLinearFitResults(&slope, &intcpt, &correctedRMS);
    return correctedRMS < simpleSigma ? correctedRMS : simpleSigma;
}

// The smallest Dec scatter of the run's overlapping 2-minute windows, false without 2 samples in a row. A run of up to
// 2.4 minutes is one window. A window ends at a gap in the samples (the star was lost), and one of less than 1.6
// minutes is left out, unless there is no longer one: then the longest gives the answer.
static bool QuietestScatter(const AxisStats& decAxis, double *best)
{
    const double MEASUREMENT_WINDOW_SIZE = 120.; // seconds
    const double WINDOW_ADJUSTMENT = MEASUREMENT_WINDOW_SIZE / 2.;

    unsigned int const count = decAxis.GetCount();
    bool const longRun =
        count > 1 && decAxis.GetLastEntry().DeltaTime - decAxis.GetEntry(0).DeltaTime > 1.2 * MEASUREMENT_WINDOW_SIZE;

    bool found = false; // a window of at least 1.6 minutes
    double longestSpan = -1.;
    double longestScatter = 0.;

    unsigned int start = 0;
    while (start < count)
    {
        AxisStats window;
        double const tStart = decAxis.GetEntry(start).DeltaTime;
        unsigned int end = start; // the window's last sample
        double tEnd = tStart;
        window.AddGuideInfo(tStart, decAxis.GetEntry(start).StarPos, 0);
        bool full = false;
        while (!full && end + 1 < count)
        {
            StarDisplacement const next = decAxis.GetEntry(end + 1);
            if (!FollowsOn(tEnd, next.DeltaTime))
                break;
            window.AddGuideInfo(next.DeltaTime, next.StarPos, 0);
            tEnd = next.DeltaTime;
            ++end;
            full = longRun && tEnd - tStart >= MEASUREMENT_WINDOW_SIZE;
        }

        if (window.GetCount() > 1)
        {
            double const span = tEnd - tStart;
            double const scatter = WindowScatter(window);
            if (longRun && span >= 0.8 * MEASUREMENT_WINDOW_SIZE)
            {
                *best = found ? std::min(*best, scatter) : scatter;
                found = true;
            }
            if (span > longestSpan)
            {
                longestSpan = span;
                longestScatter = scatter;
            }
        }

        if (full)
        {
            // The windows overlap by a minute. The next one starts at the first sample inside that minute, always
            // later than this one did: a window that starts where the last one started never ends (#344)
            do
                ++start;
            while (decAxis.GetEntry(start).DeltaTime <= tEnd - WINDOW_ADJUSTMENT);
        }
        else
            start = end + 1; // after the gap, or the end of the run
    }

    if (!found && longestSpan >= 0.)
    {
        *best = longestScatter;
        found = true;
    }
    return found;
}

MinMoveRecs ComputeMinMoveRecs(const AxisStats& decAxis, const MinMoveInputs& in)
{
    double bestEstimate = 0.;
    double multiplier_dec = (in.pxScale < 1.5) ? 1.28 : 1.65; // 20% or 10% activity target based on normal distribution
    double minMoveFloor = 0.1;

    bool const measured = QuietestScatter(decAxis, &bestEstimate);

    if (in.multiStar)
    {
        bestEstimate *= 0.9;
        minMoveFloor = 0.05;
    }
    // 65% of Dec recommendation, but 100% for encoder mounts
    double multiplier_ra = in.hpEncoders ? 1.0 : 0.65;

    MinMoveRecs r;
    r.seeingEstimatePx = bestEstimate;
    // round up to next multiple of .05, but do not go below 0.05 pixel
    double const unit = 0.05;
    double roundUpEst = std::max(round(bestEstimate * multiplier_dec / unit + 0.5) * unit, unit);
    if (measured)
    {
        // No more than 1.25 arc-sec: more is hardly credible, but the seeing was bad, so the advice stays at the limit.
        // The smart default used here before is much smaller, so worse seeing got a smaller min-move (#352)
        double const maxMinMove = in.pxScale > 0. ? std::max(1.25 / in.pxScale, unit) : roundUpEst;
        r.dec = std::min(roundUpEst, maxMinMove);
        r.seeingBased = true;
    }
    else
    {
        // Nothing measured: the smart default min-move for this image scale
        r.dec = in.smartDefaultDecMinMove;
        r.seeingBased = false;
    }
    r.ra = std::max(minMoveFloor, r.dec * multiplier_ra);
    return r;
}

ExposureRange RecommendExposure(double raHighFreqRms, double maxRaRatePxPerSec, bool hpEncoders)
{
    double multiplier_ra = 1.0; // 66% prediction interval
    double ideal_min_exposure = hpEncoders ? 4.0 : 2.0;
    double ideal_max_exposure = hpEncoders ? 8.0 : 4.0;

    // Encoder mounts: fixed range, with variable delay controlling the guide cadence
    if (hpEncoders)
        return ExposureRange { ideal_min_exposure, ideal_max_exposure };

    // adjust the min-exposure downward if drift limiting exposure is lower; then adjust range accordingly
    double drift_exp;
    if (maxRaRatePxPerSec > 0)
        drift_exp = ceil((multiplier_ra * raHighFreqRms / maxRaRatePxPerSec) / 0.5) * 0.5; // Rounded up to nearest 0.5 sec
    else
        drift_exp = ideal_min_exposure;

    double min_rec_range = 2.0;
    ExposureRange e;
    e.min = std::max(1.0, std::min(drift_exp, ideal_min_exposure)); // smaller of drift and ideal, never less than 1.0

    if (drift_exp > e.min)
    {
        if (drift_exp < ideal_max_exposure)
            e.max = std::max(drift_exp, e.min + min_rec_range);
        else
            e.max = ideal_max_exposure;
    }
    else
        e.max = e.min + min_rec_range;

    return e;
}

double DriftLimitingExposure(double raMinMove, double maxRaRatePxPerSec)
{
    return maxRaRatePxPerSec > 0.0 ? raMinMove / maxRaRatePxPerSec : 0.0;
}

BacklashRec RecommendBacklash(int backlashMs, bool hpEncoders)
{
    BacklashRec r;
    if (backlashMs > 0)
        r.recommendedMs = std::max((backlashMs / 10) * 10, 10); // round down to nearest 10ms
    else
        r.recommendedMs = 0;

    bool largeBL = backlashMs > MAX_BACKLASH_COMP_MS;
    if (hpEncoders)
        r.advice = BacklashAdvice::Encoders;
    else if (backlashMs < 100)
        r.advice = BacklashAdvice::Small; // assume it was a small measurement error
    else if (!largeBL)
        r.advice = BacklashAdvice::Compensate;
    else
        r.advice = BacklashAdvice::TooLarge;

    r.applicable = r.advice == BacklashAdvice::Compensate && r.recommendedMs > 100;
    return r;
}

DecDirection SingleDirectionDecGuideMode(double decDriftPxPerMin)
{
    return decDriftPxPerMin >= 0 ? DecDirection::South : DecDirection::North;
}

bool LikelyBacklash(const LikelyBacklashInputs& in)
{
    // Just ran the BLT and the result is too big for BLC
    if (in.bltCompleted && in.bltMs > MAX_BACKLASH_COMP_MS)
        return true;
    // May have tried BLC in the past with a too-large pulse size
    if (in.compPulseMs > MAX_BACKLASH_COMP_MS)
        return true;
    // If guide mode isn't 'Auto' or 'None', user can benefit from larger polar alignment error
    if (!in.decModeAutoOrNone)
        return true;
    // See if the last calibration showed little or no Dec movement to the south
    if (in.calHasDecSteps)
        return in.calSouthDist <= 0.1 * in.calNorthDist;
    return false;
}

PaAdvice RecommendPolarAlignment(double errorArcmin, bool likelyBacklash)
{
    if (errorArcmin <= 5.0)
        return PaAdvice::None;
    // If the mount looks like it has large Dec backlash, ignore alignment error below 10 arc-min
    if (likelyBacklash)
        return errorArcmin > 10.0 ? PaAdvice::Redo : PaAdvice::None;
    return errorArcmin < 10.0 ? PaAdvice::Improve : PaAdvice::Redo;
}

bool RecommendLowpass2ForDec(bool hpEncoders, bool smallBacklash, const std::string& decAlgoClass)
{
    // Uses encoders or has zero backlash; ResistSwitch automatically rules out AO's
    return (hpEncoders || smallBacklash) && decAlgoClass == "ResistSwitch";
}

int RecommendedBinning(double currScale, int currBinning, double targetScale, const std::vector<int>& choices, int maxBinning)
{
    double bin1scale = currScale / currBinning;
    for (int binning : choices)
    {
        if (bin1scale * binning >= targetScale)
            return binning;
    }
    return maxBinning;
}

Recommendations Recommend(const AxisStats& decAxis, const RecommendationInputs& in)
{
    Recommendations r;

    MinMoveInputs mm;
    mm.pxScale = in.pxScale;
    mm.multiStar = in.multiStar;
    mm.hpEncoders = in.hpEncoders;
    mm.smartDefaultDecMinMove = in.smartDefaultDecMinMove;
    r.minMove = ComputeMinMoveRecs(decAxis, mm);

    r.exposure = RecommendExposure(in.raHighFreqRms, in.maxRaRatePxPerSec, in.hpEncoders);
    r.driftLimitingExposure = DriftLimitingExposure(r.minMove.ra, in.maxRaRatePxPerSec);
    r.driftUnknown = r.driftLimitingExposure <= 0. && !in.raRateMeasured;

    // Binning opportunity if image scale is < 0.5
    r.recommendBinning = in.pxScale < 0.5 && in.currBinning < in.maxBinning;
    r.binning = r.recommendBinning ? RecommendedBinning(in.pxScale, in.currBinning, 0.5, in.binningChoices, in.maxBinning)
                                   : in.currBinning;

    r.recalibrate = in.suspectCalibration;
    r.brighterStar = in.avgSnr < 10.0;

    LikelyBacklashInputs likely = in.likely;
    likely.bltCompleted = in.bltCompleted;
    likely.bltMs = in.backlashMs;
    r.pa = RecommendPolarAlignment(in.polarAlignErrorArcmin, LikelyBacklash(likely));

    r.improveFocus = in.pxScale > 1.0 && in.starHfd > 4.5;
    r.raMinMove = in.raAlgoHasMinMove;
    r.decMinMove = in.decAlgoHasMinMove;

    r.hasBacklash = in.bltCompleted;
    r.backlash = RecommendBacklash(in.bltCompleted ? in.backlashMs : 0, in.hpEncoders);
    r.singleDirection = SingleDirectionDecGuideMode(in.decDriftPxPerMin);
    bool smallBacklash =
        in.bltCompleted && (r.backlash.advice == BacklashAdvice::Small || r.backlash.advice == BacklashAdvice::Encoders);
    r.decAlgoLowpass2 = RecommendLowpass2ForDec(in.hpEncoders, smallBacklash, in.decAlgoClass);

    return r;
}

static const ApplyItem APPLY_ORDER[] = { ApplyItem::Exposure,   ApplyItem::MinMoveRa,   ApplyItem::DecAlgorithm,
                                         ApplyItem::MinMoveDec, ApplyItem::DecBacklash, ApplyItem::DecGuideMode };

const char *BacklashOutcomeName(BacklashOutcome outcome)
{
    switch (outcome)
    {
    case BacklashOutcome::Valid:
        return "valid";
    case BacklashOutcome::Impaired:
        return "impaired";
    case BacklashOutcome::Aborted:
        return "aborted";
    case BacklashOutcome::NotRun:
        break;
    }
    return "";
}

bool BacklashOutcomeUsable(BacklashOutcome outcome)
{
    return outcome == BacklashOutcome::Valid || outcome == BacklashOutcome::Impaired;
}

bool BacklashIsLowerBound(BacklashOutcome outcome, int backlashMs)
{
    return outcome == BacklashOutcome::Impaired || (outcome == BacklashOutcome::Valid && backlashMs >= 5000);
}

std::string BacklashLogText(BacklashOutcome outcome, int backlashMs, double sigmaMs, double gearAngleArcsec,
                            double gearAngleSigmaArcsec)
{
    if (!BacklashOutcomeUsable(outcome))
        return std::string();

    const char *preamble = BacklashIsLowerBound(outcome, backlashMs) ? ">=" : "";
    char buf[160];
    if (outcome == BacklashOutcome::Valid)
        std::snprintf(buf, sizeof(buf), "%s %d  +/-  %0.0f ms (%0.1f  +/-  %0.1f arc-sec)", preamble, std::max(0, backlashMs),
                      sigmaMs, std::max(0., gearAngleArcsec), gearAngleSigmaArcsec);
    else
        std::snprintf(buf, sizeof(buf), "%s %d  +/-  ms (test impaired)", preamble, std::max(0, backlashMs));
    return buf;
}

const char *ApplyItemName(ApplyItem item)
{
    switch (item)
    {
    case ApplyItem::Exposure:
        return "exposure";
    case ApplyItem::MinMoveRa:
        return "min_move_ra";
    case ApplyItem::DecAlgorithm:
        return "dec_algorithm";
    case ApplyItem::MinMoveDec:
        return "min_move_dec";
    case ApplyItem::DecBacklash:
        return "dec_backlash";
    case ApplyItem::DecGuideMode:
        return "dec_guide_mode";
    }
    return "";
}

bool PlanApply(const std::vector<std::string>& which, std::vector<ApplyItem> *plan, std::string *badName)
{
    plan->clear();
    std::vector<bool> wanted(std::size(APPLY_ORDER), false);
    for (const std::string& name : which)
    {
        size_t i = 0;
        while (i < std::size(APPLY_ORDER) && name != ApplyItemName(APPLY_ORDER[i]))
            i++;
        if (i == std::size(APPLY_ORDER))
        {
            *badName = name;
            return false;
        }
        wanted[i] = true;
    }
    for (size_t i = 0; i < std::size(APPLY_ORDER); i++)
        if (wanted[i])
            plan->push_back(APPLY_ORDER[i]);
    return !plan->empty();
}

std::string ApplyFailureMessage(ApplyItem failed, const std::string& reason, const std::vector<ApplyItem>& applied)
{
    std::string msg = std::string(ApplyItemName(failed)) + ": " + reason;
    if (applied.empty())
        return msg + "; nothing was applied";
    msg += "; already applied and saved: ";
    for (size_t i = 0; i < applied.size(); i++)
        msg += (i ? ", " : "") + std::string(ApplyItemName(applied[i]));
    return msg;
}

bool SameSession(const SessionStamp& run, const SessionStamp& now, std::string *why)
{
    const char *reason = nullptr;
    if (now.profileId != run.profileId)
        reason = "the profile has changed";
    else if (!now.mountConnected || !now.cameraConnected)
        reason = "the camera or mount is disconnected";
    else if (now.mountId != run.mountId || now.cameraId != run.cameraId || now.gearConnects != run.gearConnects)
        reason = "the camera or mount was reconnected";
    if (reason && why)
        *why = reason;
    return reason == nullptr;
}

} // namespace ga_math
