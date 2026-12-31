/*
 *  calibration_fit.h
 *  PHD Guiding
 *
 *  The least-squares fit behind the calibration's RA angle, RA rate and star
 *  drift (#349): the star's position against the guide pulses sent and the
 *  clock, over the West and East legs. Kept free of wx; tested in
 *  tests/closed_loop/test_calibration_fit.cpp.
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

#ifndef CALIBRATION_FIT_H_INCLUDED
#define CALIBRATION_FIT_H_INCLUDED

#include <optional>
#include <vector>

namespace calibration_fit
{

// A star position of the West or East leg
struct RaSample
{
    double pulseMs = 0.; // the West pulses less the East pulses sent before it
    double timeMs = 0.; // when it was measured, on any monotonic clock
    double x = 0.;
    double y = 0.;
};

struct RaFit
{
    // the star's motion per ms of West pulse, px
    double pulseX = 0.;
    double pulseY = 0.;
    // the star's drift per ms of clock time, px
    double driftX = 0.;
    double driftY = 0.;
    // the East pulse the RA backlash took up, 0 when the samples do not show any
    double backlashMs = 0.;
};

// The fewest East pulses the fit takes. The two legs' speeds give the pulse rate and the drift; telling
// backlash at the reversal from drift needs a third East position.
constexpr int MIN_EAST_SAMPLES = 3;

// The most the drift may move the star over a measured leg, as a part of what the pulses moved it. Above it the leg
// says too little about the pulses.
constexpr double MAX_DRIFT_SHARE = 0.5;

// Fits position = start + pulse * P + drift * t to samples, the West leg and then the East leg in the order
// they were measured. Neither leg can be left out: at a steady cadence P and t grow together on one leg, so it
// cannot tell drift from pulses, and on the other leg P shrinks while t grows.
//
// P is the pulse that reached the axis: a reversal loses the first backlashMs of its pulses. The backlash is
// searched from 0 to half the East leg, and used only when it explains the samples clearly better than none does,
// so centroid noise is not fitted as backlash. startsEngagedEast says the leg before the first sample went East,
// so the West leg starts with a reversal too.
//
// nullopt when the samples cannot tell: fewer than MIN_EAST_SAMPLES after the West leg, a clock that did not
// advance or advanced with the pulses only, or a drift that moved the star over half as far as the West pulses
// did. That last one is a star that was bumped or an East leg that did not move the mount, not drift.
std::optional<RaFit> FitRaLegs(const std::vector<RaSample>& samples, bool startsEngagedEast);

} // namespace calibration_fit

#endif // CALIBRATION_FIT_H_INCLUDED
