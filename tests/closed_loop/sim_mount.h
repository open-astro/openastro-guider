// SimMount: a simulated equatorial mount seen through a guide camera, for
// closed-loop tests of the calibration state machine (#142).
//
// It is not a physics model. It is the smallest model that reproduces what
// Scope's calibration measures: the image direction and rate of a West and a
// North guide pulse, a Dec mirror, non-orthogonal axes, RA motion shrinking
// with cos(Dec), Dec backlash as dead time on each reversal, centroid noise,
// and the RA/Dec coordinates and guide rates the mount reports.
//
// Image conventions (PHD's, see PHD_Point::Angle):
//   - a West pulse moves the star along westAngleDeg in the image, so the
//     calibration's xAngle, start.Angle(cur) = atan2(start - cur), is
//     norm(westAngle + 180);
//   - a North pulse moves the star along westAngle - 90 (decMirrored false)
//     or westAngle + 90 (decMirrored true), plus nonOrthoDeg. The
//     calibration's yAngle, cur.Angle(start), is that direction;
//   - East and South are the opposite directions.
//
// All randomness comes from a seeded mt19937_64 with a local Box-Muller, so a
// seed gives the same frames on every platform (std::normal_distribution is
// implementation-defined).

#ifndef CLOSED_LOOP_SIM_MOUNT_H
#define CLOSED_LOOP_SIM_MOUNT_H

#include "alpaca_errors.h"

#include <cstdint>
#include <optional>
#include <random>
#include <utility>
#include <vector>

namespace closed_loop
{

struct Pt
{
    double x = 0.;
    double y = 0.;
    bool valid = false;
};

// Same values as GUIDE_DIRECTION in src/mount.h
enum class Dir
{
    North = 0,
    South = 1,
    East = 2,
    West = 3
};

enum class ProbeKind
{
    Coordinates = 0,
    GuideRates = 1,
    CanPulseGuide = 2
};

// PHD's norm_angle (image_math.h): radians into [-pi, pi)
double NormAngle(double rad);
double Radians(double deg);
double Degrees(double rad);

struct SimMountConfig
{
    double westAngleDeg = 30.; // image direction of the star's motion on a West pulse
    bool decMirrored = false; // false: North moves the star at west - 90 deg; true: west + 90
    double nonOrthoDeg = 0.; // extra rotation of the North axis
    double raPxPerMsAtEquator = 0.003878; // FL400, 3.75 um, bin 1, 0.5x sidereal
    double decPxPerMs = 0.003878;
    double trueDecDeg = 0.; // RA image motion scales with cos(trueDec)
    std::optional<double> reportedDecDeg; // the Dec the mount reports; unset = trueDecDeg
    bool reportDec = true; // false: the mount reports no Dec (UNKNOWN_DECLINATION)
    double decBacklashMs = 0.; // dead time consumed by the first pulse(s) after a Dec reversal
    bool decEngagedSouth = true; // the Dec gear starts engaged for South, so the first North pulse meets the backlash
    double noiseSigmaPx = 0.; // Gaussian centroid noise, per axis
    uint64_t seed = 1;
    bool coordinates = true; // GetCoordinates succeeds
    bool raParityOdd = false; // West increases RA instead of decreasing it
    bool decParityOdd = false; // North decreases Dec instead of increasing it
    bool guideRates = true; // GetGuideRates succeeds
    double raGuideDegPerSec = 0.5 * 15. / 3600.; // 0.5x sidereal
    double decGuideDegPerSec = 0.5 * 15. / 3600.;
    bool canPulseGuide = true;
    double startX = 512.;
    double startY = 384.;
    double startRaHours = 6.;
    double raBacklashMs = 0.; // dead time after each RA reversal; the RA gear starts engaged for West (tracking)
    double driftXPxPerS = 0.; // steady star drift in the image, on the sim's clock (#349)
    double driftYPxPerS = 0.;
    double raPeriodicErrorPx = 0.; // amplitude of a sinusoidal RA error along the West direction, on the sim's clock
    double raPeriodS = 288.;
    double raPhaseDeg = 0.;
    double exposureMs = 2000.; // the clock's advance per frame, the star lost or not
    int lostPerFrame = 0; // frames the star is lost on before each one it is found on
    bool flipMirrorsDec = true; // a pier flip also mirrors Dec and reverses its parity (GEM)
};

class SimMount
{
public:
    explicit SimMount(const SimMountConfig& cfg);

    // The star centroid on the next frame: true position plus noise
    Pt Observe();

    // A guide pulse, applied at once; the clock advances by it. RA/Dec coordinates move with it.
    void Pulse(Dir dir, int ms);

    // The exposures up to the next frame the star is found on: the clock and the drift go on, the star is
    // lost on cfg.lostPerFrame frames and those LoseFrames added
    void NextFrame();
    void LoseFrames(int count) { m_loseNext += count; }
    double TimeMs() const { return m_timeMs; }
    unsigned int FrameNumber() const { return m_frameNumber; }

    // The next count PulseGuide calls fail with error. moved: the mount makes the pulse all the same (its reply
    // was lost); otherwise it only takes its time.
    void FailPulses(int count, const AlpacaErrors::CallError& error, bool moved);
    // The mount answers the next count pulses with an Alpaca error and does not make them
    void RefusePulses(int count);
    const AlpacaErrors::CallError& LastPulseError() const { return m_lastPulseError; }
    int FailedPulses() const { return m_failedPulses; }

    // Moves the star in the image without a pulse (drift, a bump)
    void Displace(double dx, double dy);
    void MoveTo(double x, double y);

    // Meridian flip: the West direction turns 180 deg; if flipMirrorsDec, Dec mirrors
    // and its parity reverses (North keeps its image direction, so it moves south)
    void FlipPier();

    // Probes, in the mount's own terms. Each call is counted and logged.
    bool Coordinates(double *raHours, double *decDeg); // false = unavailable
    bool GuideRates(double *raDegPerSec, double *decDegPerSec); // false = error
    bool CanPulseGuide();

    // The mount's reported Dec in radians, or nullopt when it reports none. Not counted as a probe.
    std::optional<double> ReportedDecRad() const;

    // Ground truth
    double ExpectedXAngle() const; // radians, the calibration's xAngle
    double ExpectedYAngle() const; // radians, the calibration's yAngle
    double RaPxPerMs() const; // image rate of RA at the true Dec
    double DecPxPerMs() const;
    Pt TruePosition() const;
    const std::vector<std::pair<Dir, int>>& Pulses() const { return m_pulses; }
    const std::vector<ProbeKind>& ProbeLog() const { return m_probeLog; }
    const SimMountConfig& Config() const { return m_cfg; }

    int probeCalls[3] = { 0, 0, 0 }; // indexed by ProbeKind

private:
    double NorthAngleRad() const;
    double Gaussian();
    void PassTime(double ms);

    SimMountConfig m_cfg;
    double m_x;
    double m_y;
    double m_raHours;
    double m_decDeltaDeg = 0.;
    bool m_decEngagedNorth;
    double m_decSlackMs = 0.;
    bool m_raEngagedWest = true;
    double m_raSlackMs = 0.;
    double m_timeMs = 0.;
    unsigned int m_frameNumber = 0;
    int m_loseNext = 0;
    int m_failPulses = 0;
    int m_failedPulses = 0;
    AlpacaErrors::CallError m_failPulsesError;
    bool m_failPulsesMoved = false;
    AlpacaErrors::CallError m_lastPulseError; // Kind::None after a good pulse
    std::mt19937_64 m_rng;
    bool m_haveSpare = false;
    double m_spare = 0.;
    std::vector<std::pair<Dir, int>> m_pulses;
    std::vector<ProbeKind> m_probeLog;
};

} // namespace closed_loop

#endif // CLOSED_LOOP_SIM_MOUNT_H
