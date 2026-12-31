/*
 *  calibration_run.cpp
 *  PHD Guiding
 *
 *  The mount calibration state machine, moved out of
 *  Scope::UpdateCalibrationState (#142): each wx/app call became an Effect, a
 *  Probe call or a Fail. Since #349 it also takes star drift out of the
 *  result, measures a leg again that lost too many frames and sends a refused
 *  pulse again; with none of those it makes the old code's calls in the old
 *  order (test_calibration_run_parity.cpp has the exceptions).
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

#include "calibration_run.h"

#include "calibration_transform.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>

namespace calibration_run
{

namespace
{
    // PHD_Point (point.h): a.dX(b), a.dY(b), a.Distance(b), a.Angle(b)
    double DX(const Pt& a, const Pt& b)
    {
        return a.x - b.x;
    }

    double DY(const Pt& a, const Pt& b)
    {
        return a.y - b.y;
    }

    double Distance(const Pt& a, const Pt& b)
    {
        return std::hypot(DX(a, b), DY(a, b));
    }

    double Angle(const Pt& a, const Pt& b)
    {
        double dX = DX(a, b);
        double dY = DY(a, b);
        double dRet = 0.0;
        if (dX != 0 || dY != 0)
            dRet = std::atan2(dY, dX);
        return dRet;
    }

    // image_math.h
    double NormAngle(double val)
    {
        double const start = -M_PI;
        double const end = M_PI;
        double const range = end - start;
        double const ofs = val - start;
        return val - std::floor(ofs / range) * range;
    }

    double Degrees(double radians)
    {
        return radians * 180. / M_PI;
    }

    double Radians(double degrees)
    {
        return degrees * M_PI / 180.;
    }

    // phd.h
    int DivRoundUp(int x, int y)
    {
        return (x + y - 1) / y;
    }

    // Convert camera coords to mount coords (Scope's MountCoords): the Dec component
    double MountY(const Pt& cameraVector, double xCalibAngle, double yCalibAngle)
    {
        double yAngleError = NormAngle((xCalibAngle - yCalibAngle) + M_PI / 2);
        return calibration_transform::CameraToMount(cameraVector.x, cameraVector.y, xCalibAngle, yAngleError).mount.y;
    }

    Pt Minus(const Pt& a, const Pt& b)
    {
        return Pt::At(a.x - b.x, a.y - b.y);
    }

    // Scope's GetRADecCoordinates: an unavailable reading invalidates the point
    void GetRADecCoordinates(Probe& probe, Pt *coords)
    {
        double ra;
        double dec;
        if (probe.Coordinates(&ra, &dec))
            *coords = Pt::At(ra, dec);
        else
            coords->valid = false;
    }

    std::string VFormat(const char *format, va_list args)
    {
        va_list copy;
        va_copy(copy, args);
        int n = std::vsnprintf(nullptr, 0, format, copy);
        va_end(copy);
        if (n <= 0)
            return std::string();
        std::string buf((size_t) n + 1, '\0');
        std::vsnprintf(buf.data(), buf.size(), format, args);
        buf.resize((size_t) n);
        return buf;
    }

    void LogStep(Sink& sink, const StepRecord& info)
    {
        Effect e;
        e.kind = Effect::LogStep;
        e.rec = info;
        sink.Emit(e);
    }

    void Move(Sink& sink, Dir dir, int ms)
    {
        Effect e;
        e.kind = Effect::Move;
        e.dir = dir;
        e.ms = ms;
        sink.Emit(e);
    }

    void DirectComplete(Sink& sink, bool ra, double angle, double rate, Parity parity)
    {
        Effect e;
        e.kind = Effect::DirectComplete;
        e.ra = ra;
        e.angle = angle;
        e.rate = rate;
        e.parity = parity;
        sink.Emit(e);
    }

    FrameResult Failed(Fail fail)
    {
        FrameResult r;
        r.outcome = Outcome::Failed;
        r.fail = fail;
        return r;
    }
} // namespace

void CalibrationRun::Status(Sink& sink, const StepRecord& info, Message message, int number)
{
    Effect e;
    e.kind = Effect::Status;
    e.rec = info;
    e.message = message;
    e.number = number;
    sink.Emit(e);
}

void CalibrationRun::Debug(Sink& sink, const char *format, ...)
{
    Effect e;
    e.kind = Effect::Debug;
    va_list args;
    va_start(args, format);
    e.text = VFormat(format, args);
    va_end(args);
    sink.Emit(e);
}

// #141. The step is sized for the equator (the calibration step calculator,
// or the user). At Dec d a pulse moves the star cos(d) as far in RA, so the
// West leg needs 1/cos(d) as many pulses: 46 at 75 deg for the 12 a 550 ms
// step takes at the equator, and over the 61 it may send above about 79 deg.
// Growing the RA pulse by 1/cos(d) keeps the leg near its equator count;
// the total pulse time, and so the time the leg takes, stays the same.
//
// The cap. CalstepDialog::GetCalibrationStepSize limits its own Dec
// adjustment to 2x (MaxPulse keeps MIN_STEPS steps), because there one step
// serves both axes and a longer one would cut the Dec leg below MIN_STEPS.
// Only the RA leg scales here, so that reason does not apply; the cap only
// bounds the harm of a wrong Dec reading. At 4x a mount that reports 85 deg
// while it points at the equator moves the star 4 * 2.13 = 8.5 px a pulse on
// the audit profile, under the default 15 px search region, and the
// calibration still completes in 3 steps (with the too-few-steps advisory).
// A 2x cap would still fail at 85 deg (68 pulses); 4x calibrates to about
// 87 deg.
//
// RA_STEP_MAX_MS keeps a grown pulse under the 30 s HTTP timeout AlpacaClient
// gives a PulseGuide that blocks while it runs: a step over 6250 ms would
// otherwise reach it near the pole. A step already longer is left as it was.
int RaCalibrationStepMs(int stepMs, std::optional<double> declinationRad)
{
    if (!declinationRad || !std::isfinite(*declinationRad))
        return stepMs;
    double c = std::max(std::fabs(std::cos(*declinationRad)), 1.0 / RA_STEP_MAX_SCALE);
    double scaled = std::min(std::ceil(stepMs / c), (double) std::max(stepMs, RA_STEP_MAX_MS));
    return std::max(stepMs, (int) scaled);
}

// #156. Backlash clearing looks for North pulses that move the star at least
// 0.6 of a pulse's move. xRate is the RA image rate at the Dec, cos(Dec) times
// the equator's, but a Dec pulse moves the star as far at every Dec, so the
// RA rate made the step shrink toward the pole: 1.28 px at the equator on the
// audit profile, 0.22 px at 80 deg, where centroid noise between two frames
// passes for a move and clearing could end with backlash left for the North
// leg to measure into yRate. Dividing the cos(Dec) back out gives the Dec
// leg's move (OnFrame then applies the Dec/RA guide-rate ratio, as before).
//
// No cap like RA_STEP_MAX_SCALE: a step the mount cannot make only means no
// move is accepted, and clearing goes on once the star has moved the
// calibration distance (more than BL_MIN_CLEARING_DISTANCE), as for a mount
// whose moves are all too small. That is also what a wrong Dec reading
// costs: 85 deg reported at the equator looks for 11.5x the move, and any
// reading whose cos is under 0.6 of the true one accepts none. Clearing then
// uses up the calibration distance before the North leg, the star goes about
// twice that distance North, and as the South leg only sends back the North
// leg and the nudge is at most MAX_NUDGES + 1 pulses of a step, it ends about
// one calibration distance from the lock. A cap would only bring the
// near-pole step back toward noise. BACKLASH_MIN_COS_DEC keeps a Dec read at
// the pole finite. An unknown or non-finite Dec keeps the RA-rate step, bit
// for bit.
double BacklashClearingStepPx(double xRate, int stepMs, std::optional<double> declinationRad)
{
    double rate = xRate;
    if (declinationRad && std::isfinite(*declinationRad))
        rate /= std::max(std::fabs(std::cos(*declinationRad)), BACKLASH_MIN_COS_DEC);
    return rate * stepMs * 0.6;
}

// #154. Two unit vectors exactly antiparallel have a cosine of -1, but the
// rounded direction cosines and products can put it a hair past -1 (or past
// +1 for parallel ones), where acos gives NaN and the nudge would stop as
// "wrong direction" when it is the right one. Clamped, the angle is pi (or
// 0). std::clamp passes a NaN through (both comparisons are false), so the
// star exactly on the lock (0/0) still gives NaN and ends the nudge there.
double NudgeAngle(double nudgeDirCosX, double nudgeDirCosY, double northDirCosX, double northDirCosY)
{
    double cos_theta = nudgeDirCosX * northDirCosX + nudgeDirCosY * northDirCosY;
    return std::acos(std::clamp(cos_theta, -1.0, 1.0));
}

void CalibrationRun::Begin(const Pt& initialLocation, std::optional<double> declinationRad)
{
    m_declinationRad = declinationRad;
    m_calibrationSteps = 0;
    m_calibrationInitialLocation = initialLocation;
    m_calibrationStartingLocation.valid = false;
    m_calibrationStartingCoords.valid = false;
    m_state = State::GoWest;
    m_measured = Measured();
    m_eastAlertShown = false;
    m_completeReported = false;
    m_sentPulse.reset();
    m_refusedPulses = 0;
    m_lastFrameNumber.reset();
    m_lostFrames = 0;
    m_legRepeated = false;
    m_raSamples.clear();
    m_raPulseMs = 0.;
    m_driftX = m_driftY = 0.;
}

void CalibrationRun::Clear()
{
    m_state = State::Cleared;
    m_sentPulse.reset();
}

void CalibrationRun::SendPulse(Sink& sink, Dir dir, int ms)
{
    m_sentPulse = Pulse { dir, ms };
    if (dir == Dir::West)
        m_raPulseMs += ms;
    else if (dir == Dir::East)
        m_raPulseMs -= ms;

    Move(sink, dir, ms);
}

// #349. The step counts and m_raPulseMs already have the pulse, so sending it again makes them true. The frame
// is no step: it is not logged or measured, and the time it took is in the next frame's.
FrameResult CalibrationRun::ResendRefusedPulse(Sink& sink)
{
    if (++m_refusedPulses >= MAX_REFUSED_PULSES)
        return Failed(Fail::PulsesFailed);

    Debug(sink, "Calibration pulse dir=%d dur=%d refused (%d in a row), sending it again\n", static_cast<int>(m_sentPulse->dir),
          m_sentPulse->ms, m_refusedPulses);
    Move(sink, m_sentPulse->dir, m_sentPulse->ms);
    return FrameResult();
}

// The next pulse of a leg that brings the star back; false when they are all sent
bool CalibrationRun::SendPulseBack(Sink& sink, Dir dir, const StepRecord& info, Message message)
{
    if (m_recenterRemaining <= 0)
        return false;

    const int duration = std::min(m_recenterDuration, m_recenterRemaining);
    Status(sink, info, message, m_calibrationSteps);
    m_recenterRemaining -= duration;
    --m_calibrationSteps;
    SendPulse(sink, dir, duration);
    return true;
}

void CalibrationRun::CountLostFrames(unsigned int frameNumber)
{
    if (m_lastFrameNumber && frameNumber > *m_lastFrameNumber)
        m_lostFrames += (int) (frameNumber - *m_lastFrameNumber - 1);
    m_lastFrameNumber = frameNumber;
}

// #349. The leg is not started again from where the star is: each try takes it a calibration distance further,
// and auto-select leaves room for one (edge_allowance.h). The return leg sends back the leg's own pulses.
void CalibrationRun::StartReturnToRepeat(Sink& sink, State returnLeg, int stepMs)
{
    Debug(sink, "%d frames lost, going back to measure the leg again\n", m_lostFrames);
    m_recenterRemaining = m_calibrationSteps * stepMs;
    m_recenterDuration = stepMs;
    m_state = returnLeg;
}

void CalibrationRun::StartWestAgain()
{
    m_legRepeated = true;
    m_lostFrames = 0;
    m_calibrationSteps = 0;
    m_calibrationStartingLocation.valid = false; // the next frame's
    m_measured.raSteps.clear();
    m_raSamples.clear();
    m_state = State::GoWest;
}

void CalibrationRun::StartNorthAgain(const Frame& frame, const Settings& s, Probe& probe, Sink& sink)
{
    m_legRepeated = true;
    m_measured.decSteps.clear();
    StartBacklashClearing(frame, s, probe, sink); // the South pulses reversed the axis
}

void CalibrationRun::StartBacklashClearing(const Frame& frame, const Settings& s, Probe& probe, Sink& sink)
{
    m_calibrationSteps = 0;
    m_calibrationStartingLocation = frame.star;
    m_calibrationStartingTimeMs = frame.timeMs;
    m_state = State::ClearBacklash;
    m_blMarkerPoint = frame.star;
    m_blMarkerTimeMs = frame.timeMs;
    GetRADecCoordinates(probe, &m_calibrationStartingCoords);
    // the Dec leg's move estimated for the Dec at Begin, the RA leg's when it is not known (#156)
    m_blExpectedBacklashStep = BacklashClearingStepPx(m_measured.xRate, s.stepMs, m_declinationRad);

    double RASpeed = 0.;
    double DecSpeed = 0.;
    if (probe.GuideRates(&RASpeed, &DecSpeed) && RASpeed != 0.0 && RASpeed != DecSpeed)
    {
        m_blExpectedBacklashStep *= DecSpeed / RASpeed;
    }

    m_blMaxClearingPulses = 8 > BL_MAX_CLEARING_TIME / s.stepMs ? 8 : BL_MAX_CLEARING_TIME / s.stepMs;
    m_blLastCumDistance = 0;
    m_blAcceptedMoves = 0;
    Debug(sink, "Backlash: Looking for 3 moves of %0.1f px, max attempts = %d\n", m_blExpectedBacklashStep,
          m_blMaxClearingPulses);
}

// #349. The West leg's own angle and rate count the drift as pulse movement. They serve until the East leg is
// done (the recenter pulse size, the East advisory); this replaces them with the fit over both legs, and only
// then is the RA result reported. A leg the fit cannot use keeps them, with no drift.
void CalibrationRun::FinishRaLegs(Sink& sink)
{
    const std::optional<calibration_fit::RaFit> fit = calibration_fit::FitRaLegs(m_raSamples, m_legRepeated);
    if (fit)
    {
        m_measured.xAngle = Angle(Pt::At(0., 0.), Pt::At(fit->pulseX, fit->pulseY));
        m_measured.xRate = std::hypot(fit->pulseX, fit->pulseY);
        m_driftX = fit->driftX;
        m_driftY = fit->driftY;
        Debug(sink, "RA fit over West and East: angle=%.1f rate=%.3f drift=%.3f,%.3f px/min backlash=%.0f ms\n",
              Degrees(m_measured.xAngle), m_measured.xRate * 1000.0, m_driftX * 60000.0, m_driftY * 60000.0, fit->backlashMs);
    }
    else
        Debug(sink, "RA fit over West and East: not usable, keeping the West leg's angle and rate\n");

    DirectComplete(sink, true, m_measured.xAngle, m_measured.xRate, m_measured.raParity);
    m_legRepeated = false; // the North leg may be repeated too
}

// The Dec angle and rate from the North leg's first and last position, less what the star drifted between them (#349).
// The rate is that of the move square to RA, the direction guiding takes Dec in (#348): RA's periodic error during the
// leg is not Dec movement. False when little of the star's move is left: the Dec axis moved little or not at all.
bool CalibrationRun::MeasureNorthLeg(const Frame& frame, const Settings& s, Sink& sink)
{
    // How much of the star's move over the leg must be the Dec axis's
    constexpr double MIN_DEC_SHARE = 0.5;

    const double elapsedMs = (double) (frame.timeMs - m_calibrationStartingTimeMs);
    const Pt northEnd = Pt::At(frame.star.x - m_driftX * elapsedMs, frame.star.y - m_driftY * elapsedMs);
    const double dist = Distance(m_calibrationStartingLocation, northEnd);

    // note: this calculation is reversed from the ra calculation, because
    // that one was calibrating WEST, but the angle is really relative
    // to EAST
    const double yAngle = Angle(northEnd, m_calibrationStartingLocation);
    const double a1 = NormAngle(m_measured.xAngle + M_PI / 2.);
    const double a2 = NormAngle(m_measured.xAngle - M_PI / 2.);
    const double squareAngle = std::fabs(NormAngle(a1 - yAngle)) < std::fabs(NormAngle(a2 - yAngle)) ? a1 : a2;
    const double decDist = dist * std::cos(yAngle - squareAngle);
    if (s.assumeOrthogonal)
        Debug(sink,
              "Assuming orthogonal axes: measured Y angle = %.1f, X angle = %.1f, orthogonal = "
              "%.1f, %.1f, best = %.1f, dist = %.2f, dec_dist = %.2f\n",
              Degrees(yAngle), Degrees(m_measured.xAngle), Degrees(a1), Degrees(a2), Degrees(squareAngle), dist, decDist);

    const double starDist = Distance(m_calibrationStartingLocation, frame.star);
    if (decDist < MIN_DEC_SHARE * starDist)
    {
        Debug(sink, "North leg: the star moved %.1f px, only %.1f px of it in Dec\n", starDist, decDist);
        return false;
    }

    const double raDrift = (m_driftX * std::cos(m_measured.xAngle) + m_driftY * std::sin(m_measured.xAngle)) * elapsedMs;
    const Pt raDriftKept = Pt::At(northEnd.x + raDrift * std::cos(m_measured.xAngle),
                                  northEnd.y + raDrift * std::sin(m_measured.xAngle));

    m_measured.yAngle = s.assumeOrthogonal ? squareAngle : yAngle;
    m_measured.yAngleRaDriftKept = s.assumeOrthogonal ? squareAngle : Angle(raDriftKept, m_calibrationStartingLocation);
    m_measured.yRate = decDist / (m_calibrationSteps * s.stepMs);
    return true;
}

FrameResult CalibrationRun::OnFrame(const Frame& frame, const Settings& s, Probe& probe, Sink& sink)
{
    FrameResult result;
    const Pt& currentLocation = frame.star;

    CountLostFrames(frame.number);
    if (frame.pulseRefused && m_sentPulse)
        return ResendRefusedPulse(sink);
    m_sentPulse.reset();
    m_refusedPulses = 0;

    if (!m_calibrationStartingLocation.valid)
    {
        m_calibrationStartingLocation = currentLocation;
        m_calibrationStartingTimeMs = frame.timeMs;
        GetRADecCoordinates(probe, &m_calibrationStartingCoords);

        char coords[64] = "N/A";
        if (m_calibrationStartingCoords.valid)
            std::snprintf(coords, sizeof(coords), "%.2f,%.1f", m_calibrationStartingCoords.x, m_calibrationStartingCoords.y);
        Debug(sink, "Scope::UpdateCalibrationState: starting location = %.2f,%.2f coords = %s\n", currentLocation.x,
              currentLocation.y, coords);
    }

    if (m_state == State::GoWest || m_state == State::GoEast)
        m_raSamples.push_back({ m_raPulseMs, (double) frame.timeMs, currentLocation.x, currentLocation.y });

    double dX = DX(m_calibrationStartingLocation, currentLocation);
    double dY = DY(m_calibrationStartingLocation, currentLocation);
    double dist = Distance(m_calibrationStartingLocation, currentLocation);
    double dist_crit = s.distancePx;
    // the West and East legs pulse for the Dec (#141); the Dec leg, backlash clearing and nudge use s.stepMs
    int raStepMs = RaCalibrationStepMs(s.stepMs, m_declinationRad);
    double blDelta;
    double blCumDelta;
    double nudge_amt;
    double nudgeDirCosX;
    double nudgeDirCosY;
    double theta;
    double southDistMoved;
    double northDistMoved;
    double southAngle;

    switch (m_state)
    {
    case State::Cleared:
        // #137: the calibration was cleared while it ran (the legacy socket server's CLEARCAL still can);
        // end it as failed instead of aborting, or staying in a state that has no next step
        return Failed(Fail::Cleared);

    case State::GoWest:
    {
        // step number in the log is the step that just finished
        StepRecord info { Leg::West, m_calibrationSteps, dX, dY, currentLocation, dist };
        LogStep(sink, info);
        m_measured.raSteps.emplace_back(dX, dY);

        if (LegLostTooManyFrames())
        {
            StartReturnToRepeat(sink, State::ReturnEast, raStepMs);
            return result;
        }

        if (dist < dist_crit)
        {
            if (m_calibrationSteps++ > MAX_CALIBRATION_STEPS)
                return Failed(Fail::RaDidNotMove);
            Status(sink, info, Message::WestStep, m_calibrationSteps);
            SendPulse(sink, Dir::West, raStepMs);
            return result;
        }

        // West calibration complete; the angle and rate are provisional, see FinishRaLegs

        m_measured.xAngle = Angle(m_calibrationStartingLocation, currentLocation);
        m_measured.xRate = dist / (m_calibrationSteps * raStepMs);

        m_measured.raParity = Parity::Unknown;
        if (m_calibrationStartingCoords.valid)
        {
            Pt endingCoords;
            GetRADecCoordinates(probe, &endingCoords);
            if (endingCoords.valid)
            {
                // true westward motion decreases RA
                double ONE_ARCSEC = 24.0 / (360. * 60. * 60.); // hours
                double dra = endingCoords.x - m_calibrationStartingCoords.x;
                if (dra < -ONE_ARCSEC)
                    m_measured.raParity = Parity::Even;
                else if (dra > ONE_ARCSEC)
                    m_measured.raParity = Parity::Odd;
            }
        }

        Debug(sink, "WEST calibration completes with steps=%d angle=%.1f rate=%.3f parity=%d\n", m_calibrationSteps,
              Degrees(m_measured.xAngle), m_measured.xRate * 1000.0, static_cast<int>(m_measured.raParity));

        m_measured.raStepCount = m_calibrationSteps;

        // for GO_EAST m_recenterRemaining contains the total remaining duration.
        // Choose the largest pulse size that will not lose the guide star or exceed
        // the user-specified max pulse

        m_recenterRemaining = m_calibrationSteps * raStepMs;

        if (s.fastRecenter)
        {
            m_recenterDuration = (int) std::floor((double) s.maxMovePx / m_measured.xRate);
            if (m_recenterDuration > s.maxRaMs)
                m_recenterDuration = s.maxRaMs;
            m_recenterDuration = std::min(m_recenterDuration, DivRoundUp(m_recenterRemaining, MIN_EAST_PULSES));
            if (m_recenterDuration < raStepMs)
                m_recenterDuration = raStepMs;
        }
        else
            m_recenterDuration = raStepMs;

        m_calibrationSteps = DivRoundUp(m_recenterRemaining, m_recenterDuration);
        m_state = State::GoEast;
        m_eastStartingLocation = currentLocation;

        // fall through
        Debug(sink, "Falling Through to state GO_EAST\n");
    }
        [[fallthrough]];

    case State::GoEast:
    {
        StepRecord info { Leg::East, m_calibrationSteps, dX, dY, currentLocation, dist };
        LogStep(sink, info);
        m_measured.raSteps.emplace_back(dX, dY);

        if (SendPulseBack(sink, Dir::East, info, Message::EastStep))
            return result;

        if (LegLostTooManyFrames())
        {
            StartWestAgain();
            return result;
        }

        // If not pulse-guiding check for obvious guide cable problem and no useful east moves
        if (!probe.CanPulseGuide())
        {
            double eastDistMoved = Distance(m_eastStartingLocation, currentLocation);
            double westDistMoved = Distance(m_calibrationStartingLocation, m_eastStartingLocation);
            double eastAngle = Angle(m_eastStartingLocation, currentLocation);
            // Want a significant east movement that re-traces the west vector to within 30 degrees
            if (std::fabs(eastDistMoved) < 0.25 * westDistMoved ||
                std::fabs(NormAngle(eastAngle - (m_measured.xAngle + M_PI))) > Radians(30))
            {
                Effect e;
                e.kind = Effect::EastAdvisory;
                sink.Emit(e);
                m_eastAlertShown = true;
            }
        }
        FinishRaLegs(sink);

        if (s.decMode == DecMode::None)
        {
            Debug(sink, "Skipping Dec calibration as DecGuideMode == NONE\n");
            m_state = State::Complete;
            m_measured.yAngle = NormAngle(m_measured.xAngle + M_PI / 2.); // choose an arbitrary angle perpendicular to xAngle
            // indicate lack of Dec calibration data, see Scope::IsCalibrated.
            m_measured.yRate = RATE_UNCALIBRATED;
            m_measured.decParity = Parity::Unknown;
            return result;
        }

        // setup for clear backlash
        dist = dX = dY = 0.0;
        StartBacklashClearing(frame, s, probe, sink);
        // fall through
        Debug(sink, "Falling Through to state CLEAR_BACKLASH\n");
    }
        [[fallthrough]];

    case State::ClearBacklash:
    {
        StepRecord info { Leg::Backlash, m_calibrationSteps, dX, dY, currentLocation, dist };
        LogStep(sink, info);
        blDelta = Distance(m_blMarkerPoint, currentLocation);
        blCumDelta = dist;

        // Want to see the mount moving north for 3 moves of >= expected distance pixels without any direction reversals
        if (m_calibrationSteps == 0)
        {
            // Get things moving with the first clearing pulse
            Debug(sink, "Backlash: Starting north clearing using pulse width of %d\n", s.stepMs);
            SendPulse(sink, Dir::North, s.stepMs);
            m_calibrationSteps = 1;
            Status(sink, info, Message::BacklashFirst, 1);
            return result;
        }

        if (blDelta >= m_blExpectedBacklashStep)
        {
            if (m_blAcceptedMoves == 0 || (blCumDelta > m_blLastCumDistance)) // Just starting or still moving in same direction
            {
                m_blAcceptedMoves++;
                Debug(sink, "Backlash: Accepted clearing move of %0.1f\n", blDelta);
            }
            else
            {
                m_blAcceptedMoves = 0; // Reset on a direction reversal
                Debug(sink, "Backlash: Rejected clearing move of %0.1f, direction reversal\n", blDelta);
            }
        }
        else
        {
            if (blCumDelta < m_blLastCumDistance)
            {
                m_blAcceptedMoves = 0;
                Debug(sink, "Backlash: Rejected small direction reversal of %0.1f px\n", blDelta);
            }
            else
                Debug(sink, "Backlash: Rejected small move of %0.1f px\n", blDelta);
        }

        if (m_blAcceptedMoves < BL_BACKLASH_MIN_COUNT) // More work to do
        {
            if (m_calibrationSteps < m_blMaxClearingPulses && blCumDelta < dist_crit)
            {
                // Still have attempts left, haven't moved the star by 25 px yet
                SendPulse(sink, Dir::North, s.stepMs);
                m_calibrationSteps++;
                m_blMarkerPoint = currentLocation;
                m_blMarkerTimeMs = frame.timeMs;
                GetRADecCoordinates(probe, &m_calibrationStartingCoords);
                m_blLastCumDistance = blCumDelta;
                Status(sink, info, Message::BacklashStep, m_calibrationSteps);
                Effect e;
                e.kind = Effect::BacklashDebug;
                e.a = blDelta;
                e.b = blCumDelta;
                sink.Emit(e);
                return result;
            }
            else
            {
                // Used up all our attempts - might be ok or not
                if (blCumDelta >= (double) BL_MIN_CLEARING_DISTANCE)
                {
                    // Exhausted all the clearing pulses without reaching the goal - but we did move the mount > 3 px (same
                    // as PHD1)
                    m_calibrationSteps = 0;
                    m_calibrationStartingLocation = currentLocation;
                    m_calibrationStartingTimeMs = frame.timeMs;
                    dX = 0;
                    dY = 0;
                    dist = 0;
                    Debug(sink,
                          "Backlash: Reached clearing limit but total displacement > 3px - proceeding with calibration\n");
                }
                else
                    return Failed(Fail::BacklashClearingFailed);
            }
        }
        else // Got our 3 moves, move ahead
        {
            // We know the last backlash clearing move was big enough - include that as a north calibration move

            // log the starting point
            StepRecord northInfo { Leg::North, 0, 0.0, 0.0, m_blMarkerPoint, 0.0 };
            LogStep(sink, northInfo);
            m_measured.decSteps.emplace_back(0.0, 0.0);

            m_calibrationSteps = 1;
            m_calibrationStartingLocation = m_blMarkerPoint;
            m_calibrationStartingTimeMs = m_blMarkerTimeMs;
            dX = DX(m_blMarkerPoint, currentLocation);
            dY = DY(m_blMarkerPoint, currentLocation);
            dist = Distance(m_blMarkerPoint, currentLocation);
            Debug(sink, "Backlash: Got 3 acceptable moves, using last move as step 1 of N calibration\n");
        }

        m_blDistanceMoved = Distance(m_blMarkerPoint, m_calibrationInitialLocation); // Need this to set nudging limit

        Debug(sink, "Backlash: North calibration moves starting at {%0.1f,%0.1f}, Offset = %0.1f px\n", m_blMarkerPoint.x,
              m_blMarkerPoint.y, m_blDistanceMoved);
        Debug(sink, "Backlash: Total distance moved = %0.1f\n", Distance(currentLocation, m_calibrationInitialLocation));

        m_lostFrames = 0;
        m_state = State::GoNorth;
        // falling through to start moving north
        Debug(sink, "Backlash: Falling Through to state GO_NORTH\n");
    }
        [[fallthrough]];

    case State::GoNorth:
    {
        StepRecord info { Leg::North, m_calibrationSteps, dX, dY, currentLocation, dist };
        LogStep(sink, info);
        m_measured.decSteps.emplace_back(dX, dY);

        if (LegLostTooManyFrames())
        {
            StartReturnToRepeat(sink, State::ReturnSouth, s.stepMs);
            return result;
        }

        if (dist < dist_crit)
        {
            if (m_calibrationSteps++ > MAX_CALIBRATION_STEPS)
                return Failed(Fail::DecDidNotMove);
            Status(sink, info, Message::NorthStep, m_calibrationSteps);
            SendPulse(sink, Dir::North, s.stepMs);
            return result;
        }

        if (!MeasureNorthLeg(frame, s, sink))
            return Failed(Fail::DecDidNotMove);
        m_measured.decStepCount = m_calibrationSteps;

        m_measured.decParity = Parity::Unknown;
        if (m_calibrationStartingCoords.valid)
        {
            Pt endingCoords;
            GetRADecCoordinates(probe, &endingCoords);
            if (endingCoords.valid)
            {
                // real Northward motion increases Dec
                double ONE_ARCSEC = 1.0 / (60. * 60.); // degrees
                double ddec = endingCoords.y - m_calibrationStartingCoords.y;
                if (ddec > ONE_ARCSEC)
                    m_measured.decParity = Parity::Even;
                else if (ddec < -ONE_ARCSEC)
                    m_measured.decParity = Parity::Odd;
            }
        }

        Debug(sink, "NORTH calibration completes with angle=%.1f rate=%.3f parity=%d\n", Degrees(m_measured.yAngle),
              m_measured.yRate * 1000.0, static_cast<int>(m_measured.decParity));

        DirectComplete(sink, false, m_measured.yAngle, m_measured.yRate, m_measured.decParity);

        // for GO_SOUTH m_recenterRemaining contains the total remaining duration.
        // Choose the largest pulse size that will not lose the guide star or exceed
        // the user-specified max pulse
        m_recenterRemaining = m_calibrationSteps * s.stepMs;

        if (s.fastRecenter)
        {
            m_recenterDuration = (int) std::floor(0.8 * (double) s.maxMovePx / m_measured.yRate);
            if (m_recenterDuration > s.maxDecMs)
                m_recenterDuration = s.maxDecMs;
            if (m_recenterDuration < s.stepMs)
                m_recenterDuration = s.stepMs;
        }
        else
            m_recenterDuration = s.stepMs;

        m_calibrationSteps = DivRoundUp(m_recenterRemaining, m_recenterDuration);
        m_state = State::GoSouth;
        m_southStartingLocation = currentLocation;

        // fall through
        Debug(sink, "Falling Through to state GO_SOUTH\n");
    }
        [[fallthrough]];

    case State::GoSouth:
    {
        StepRecord info { Leg::South, m_calibrationSteps, dX, dY, currentLocation, dist };
        LogStep(sink, info);
        m_measured.decSteps.emplace_back(dX, dY);

        if (SendPulseBack(sink, Dir::South, info, Message::SouthStep))
            return result;

        // Check for obvious guide cable problem and no useful south moves
        southDistMoved = Distance(m_southStartingLocation, currentLocation);
        northDistMoved = Distance(m_calibrationStartingLocation, m_southStartingLocation);
        southAngle = Angle(currentLocation, m_southStartingLocation);
        // Want a significant south movement that re-traces the north vector to within 30 degrees
        if (std::fabs(southDistMoved) < 0.25 * northDistMoved ||
            std::fabs(NormAngle(southAngle - (m_measured.yAngle + M_PI))) > Radians(30))
        {
            Effect e;
            e.kind = Effect::SouthAdvisory;
            if (!probe.CanPulseGuide())
            {
                if (std::fabs(southDistMoved) < 0.10 * northDistMoved)
                    e.southAdvice = SouthAdvice::NoSouthCannotPulseGuide;
                else
                    e.southAdvice = SouthAdvice::LittleSouthCannotPulseGuide;
            }
            else
                e.southAdvice = SouthAdvice::LittleSouth;
            sink.Emit(e);
        }

        m_lastLocation = currentLocation;
        // Compute the vector for the north moves we made - use it to make sure any nudging is going in the correct
        // direction These are the direction cosines of the vector
        m_northDirCosX = DX(m_calibrationInitialLocation, m_southStartingLocation) /
            Distance(m_calibrationInitialLocation, m_southStartingLocation);
        m_northDirCosY = DY(m_calibrationInitialLocation, m_southStartingLocation) /
            Distance(m_calibrationInitialLocation, m_southStartingLocation);
        //  Get magnitude and sign convention for the south moves we already made
        m_totalSouthAmt = MountY(Minus(m_southStartingLocation, m_lastLocation), m_measured.xAngle, m_measured.yAngle);
        m_state = State::NudgeSouth;
        m_calibrationSteps = 0;
        // Fall through to nudging
        Debug(sink, "Falling Through to state CALIBRATION_STATE_NUDGE_SOUTH\n");
    }
        [[fallthrough]];

    case State::NudgeSouth:
        // Nudge further South on Dec, get within 2 px North/South of starting point, don't try more than 3 times and don't
        // do nudging at all if we're starting too far away from the target
        nudge_amt = Distance(currentLocation, m_calibrationInitialLocation);
        // Compute the direction cosines for the expected nudge op
        nudgeDirCosX = DX(currentLocation, m_calibrationInitialLocation) / nudge_amt;
        nudgeDirCosY = DY(currentLocation, m_calibrationInitialLocation) / nudge_amt;
        // Compute the angle between the nudge and north move vector - they should be reversed, i.e. something close to 180
        // deg (the cosine clamped to [-1, 1], #154)
        theta = NudgeAngle(nudgeDirCosX, nudgeDirCosY, m_northDirCosX, m_northDirCosY);
        Debug(sink, "Nudge: theta = %0.2f\n", theta);
        if (std::fabs(std::fabs(theta) * 180.0 / M_PI - 180.0) < 40.0) // We're going at least roughly in the right direction
        {
            if (m_calibrationSteps <= MAX_NUDGES && nudge_amt > NUDGE_TOLERANCE && nudge_amt < dist_crit + m_blDistanceMoved)
            {
                // Compute how much more south we need to go
                double decAmt =
                    MountY(Minus(currentLocation, m_calibrationInitialLocation), m_measured.xAngle, m_measured.yAngle);
                Debug(sink, "South nudging, decAmt = %.3f, Normal south moves = %.3f\n", decAmt, m_totalSouthAmt);

                if (decAmt * m_totalSouthAmt > 0.0) // still need to move south to reach target based on matching sign
                {
                    decAmt = std::fabs(decAmt); // Sign doesn't matter now, we're always moving south
                    // wxMin, which keeps the second value when the first is NaN
                    decAmt = decAmt < (double) s.maxMovePx ? decAmt : (double) s.maxMovePx;
                    int pulseAmt = (int) std::floor(decAmt / m_measured.yRate);
                    if (pulseAmt > s.stepMs)
                        pulseAmt = s.stepMs; // Be conservative, use durations that pushed us north in the first place
                    Debug(sink, "Sending NudgeSouth pulse of duration %d ms\n", pulseAmt);
                    ++m_calibrationSteps;
                    StepRecord info { Leg::NudgeSouth, m_calibrationSteps, dX, dY, currentLocation, dist };
                    Status(sink, info, Message::NudgeSouth, m_calibrationSteps);
                    SendPulse(sink, Dir::South, pulseAmt);
                    return result;
                }
            }
        }
        else
        {
            Debug(sink, "Nudging discontinued, wrong direction: %0.2f\n", theta);
        }

        Debug(sink, "Final south nudging status: Current loc = {%.3f,%.3f}, targeting {%.3f,%.3f}\n", currentLocation.x,
              currentLocation.y, m_calibrationInitialLocation.x, m_calibrationInitialLocation.y);

        m_state = State::Complete;
        // fall through
        Debug(sink, "Falling Through to state CALIBRATION_COMPLETE\n");
        [[fallthrough]];

    case State::Complete:
        // #148: the Dec leg was skipped for DEC_NONE (the only way yRate stays
        // uncalibrated here) and the mode was switched to one that guides Dec
        // before this frame. Scope's IsCalibrated() would stay false after it
        // stored this RA-only calibration, so the guider would enter again on
        // every frame. Fail before anything is stored; the run is left cleared,
        // so a later frame fails too rather than reporting Complete.
        if (s.decMode != DecMode::None && m_measured.yRate == RATE_UNCALIBRATED)
        {
            m_state = State::Cleared;
            return Failed(Fail::DecModeChanged);
        }
        // Scope stores and reports the calibration. If Scope enters the run
        // again in this state (Mount::IsCalibrated() is false while the mount
        // is disconnected), it reports Complete again, with firstComplete false.
        result.outcome = Outcome::Complete;
        result.firstComplete = !m_completeReported;
        m_completeReported = true;
        return result;

    case State::ReturnEast:
    {
        StepRecord info { Leg::East, m_calibrationSteps, dX, dY, currentLocation, dist };
        LogStep(sink, info);
        if (!SendPulseBack(sink, Dir::East, info, Message::EastStep))
            StartWestAgain();
        return result;
    }

    case State::ReturnSouth:
    {
        StepRecord info { Leg::South, m_calibrationSteps, dX, dY, currentLocation, dist };
        LogStep(sink, info);
        if (!SendPulseBack(sink, Dir::South, info, Message::SouthStep))
            StartNorthAgain(frame, s, probe, sink);
        return result;
    }
    }

    return result;
}

} // namespace calibration_run
