/*
 *  guide_algorithm_gp_params.h
 *  PHD Guiding
 *
 *  The Gaussian Process hyperparameters that set_algo_param "periodLength"
 *  writes (#138). GuideAlgorithmGaussianProcess::SetParam used to build a
 *  zero-filled vector with only the period set, so the three signal
 *  variances went to 0 (accepted, and saved to the profile, which disables
 *  the PPEC prediction) and the three length scales back to their defaults,
 *  and the RPC still answered "could not set param". Kept free of wx so it
 *  can be unit tested (tests/algorithms/test_guide_algorithm_gp_params.cpp).
 */

#ifndef GUIDE_ALGORITHM_GP_PARAMS_H_INCLUDED
#define GUIDE_ALGORITHM_GP_PARAMS_H_INCLUDED

#include <vector>

// current is GetGPHyperparameters(), indexed by the Hyperparameters enum of
// gaussian_process_guider.h. Returns current with PKPeriodLength replaced by
// period_length and PKLengthScale by pk_length_scale, the periodic length
// scale (natural units) the algorithm last validated and saved to the
// profile: GaussianProcessGuider::GetGPHyperparameters() rebuilds that one
// through asin(sin(L * pi / P)), which gives L back only while L <= P / 2
// (P - L above that, about 0 once L > P). A vector too short to hold both is
// returned unchanged (SetGPHyperparameters rejects a vector of the wrong size).
std::vector<double> GPHyperparametersWithPeriodLength(std::vector<double> current, double pk_length_scale,
                                                      double period_length);

// How far a dither moves the gear time, in seconds, for GaussianProcessGuider::GuidingDithered with a rate of 1 (#353).
// lockMoveX is the lock position's move along the mount's X axis in px, raRate the RA guide rate at 1x sidereal in px/s.
// A West pulse, which turns the worm forward, moves the star against +X (calibration_run.cpp), so following a lock
// that moved to +X takes East pulses, which turn the worm back.
double GearTimeOfLockMove(double lockMoveX, double raRate);

#endif
