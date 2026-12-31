/*
 *  backlash_measure.h
 *  PHD Guiding
 *
 *  How much Dec backlash a North and a South leg of guide pulses show, how
 *  certain that is, and whether the trial pulse confirms it (#350). Kept free
 *  of wx so it can be unit tested (tests/guiding/test_backlash_measure.cpp).
 */

#ifndef BACKLASH_MEASURE_H_INCLUDED
#define BACKLASH_MEASURE_H_INCLUDED

#include <vector>

// The arithmetic of the Dec backlash measurement (#350), wx-free. BacklashTool moves the mount: a North leg of
// equal pulses with the backlash already taken up, the same number of pulses South, then a trial pulse of the
// measured backlash that should bring the star back to where the North leg began. Positions are mount Dec
// coordinates in px, growing to the North, one per frame.
namespace backlash_measure
{

enum class Result
{
    TooFewNorth, // the North leg was cut short: the backlash is a lower bound
    TooFewSouth, // the mount never moved South steadily
    NotCleared, // the North backlash could not be taken up before the measurement
    Erratic, // the steps are too irregular to measure anything with
    TrialMissed, // the trial pulse did not bring the star back
    Valid
};

struct Measurement
{
    Result result = Result::TooFewNorth;
    double px = 0.;
    int ms = 0;
    double sigmaPx = 0.; // one standard deviation
    double sigmaMs = 0.;
    double northRate = 0.; // px/ms without the drift, 0 if it could not be measured
    double trialMarginPx = 0.; // how far from the start a steady mount may be after both legs and the trial pulse
    size_t steadyAt = 0; // the South step the backlash was read at
    double northStep = 0.; // px a pulse moved the star North, without the drift
    double driftPerStep = 0.; // px, North positive
};

// South steps in a row that must keep up with the North steps before the backlash counts as taken up. Three, not two: a
// mount can move two steps and stall again. Not four: at 1200 ms a leg has 7 steps, and 4000 ms of backlash uses up 4.
constexpr int STEADY_SOUTH_STEPS = 3;

// Pulses in each leg: at least 8 s of them, half as much again as the clearing took, and enough for the South leg to
// take up 4 s of backlash and still make its steady steps
int LegStepCount(int pulseMs, double clearedMs);

// north: the positions before the first North pulse and after each one; south: the same for the South pulses.
// northDriftPx: how far the star drifted by itself during the North leg.
Measurement Measure(const std::vector<double>& north, const std::vector<double>& south, int pulseMs, double northDriftPx);

// The trial pulse should bring the star back to where the North leg began. It ended at trialEnd, missPx from there with
// the drift removed. Missed when that is more than the tolerance, and either more than a steady mount can miss by or
// the mount stuck again after the steps the backlash was read from: south is the leg Measure had.
bool TrialMissed(const Measurement& m, const std::vector<double>& south, double trialEnd, double missPx, double tolerancePx);

} // namespace backlash_measure

#endif
