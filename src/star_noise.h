/*
 *  star_noise.h
 *  PHD Guiding
 *
 *  How much one guide star moves by itself, for multistar_refine.h (#343): its
 *  noise against the other stars, and whether it moves with the field at all.
 *  Kept free of wx so it can be unit tested.
 */

#ifndef STAR_NOISE_H_INCLUDED
#define STAR_NOISE_H_INCLUDED

#include <algorithm>
#include <cmath>

namespace multistar_refine
{
constexpr unsigned int REFERENCE_FRAMES = 20; // a secondary star's reference is averaged over this many frames
}

class StarNoise
{
public:
    enum
    {
        MIN_NOISE_STEPS = 5, // frame-to-frame steps before Sigma() says something
        MIN_FIXED_STEPS = 20, // and before FixedOnSensor() does
        MEMORY_STEPS = 30, // the averages' length
    };

    // One frame: where the star is, and the field, each from any fixed zero. The steps from the frame before are averaged,
    // so neither a lasting difference between the two nor a slow drift counts as noise. keepNoise false: the star was
    // rejected on this frame, which says nothing about its usual noise.
    void Add(double starX, double starY, double fieldX, double fieldY, bool keepNoise)
    {
        if (m_haveLast)
        {
            double const starStepX = starX - m_starX, starStepY = starY - m_starY;
            double const fieldStepX = fieldX - m_fieldX, fieldStepY = fieldY - m_fieldY;
            Average(&m_starStepSq, starStepX * starStepX + starStepY * starStepY, ++m_steps);
            Average(&m_fieldStepSq, fieldStepX * fieldStepX + fieldStepY * fieldStepY, m_steps);
            if (keepNoise && m_lastKept)
            {
                double const dX = starStepX - fieldStepX, dY = starStepY - fieldStepY;
                // a step holds the noise of two frames, on two axes
                Average(&m_variance, (dX * dX + dY * dY) / 4., ++m_noiseSteps);
            }
        }
        m_starX = starX;
        m_starY = starY;
        m_fieldX = fieldX;
        m_fieldY = fieldY;
        m_haveLast = true;
        m_lastKept = keepNoise;
    }

    // The next frame does not follow on the last one: the star was lost, or has a new reference
    void Break() { m_haveLast = false; }
    void Clear() { *this = StarNoise(); }

    bool Known() const { return m_noiseSteps >= MIN_NOISE_STEPS; }
    // The star's noise against the field, px per axis
    double Sigma() const { return std::sqrt(m_variance); }

    // The field moves and the star does not: a hot pixel. A real star has all of the field's steps and its own noise on
    // top, so its steps are never the smaller ones.
    bool FixedOnSensor() const
    {
        double const MIN_FIELD_STEP = 0.02; // px, no field movement to judge by below it
        return m_steps >= MIN_FIXED_STEPS && m_fieldStepSq > MIN_FIELD_STEP * MIN_FIELD_STEP &&
            m_starStepSq < 0.25 * m_fieldStepSq;
    }

private:
    static void Average(double *avg, double value, unsigned int count)
    {
        *avg += (value - *avg) / std::min(count, static_cast<unsigned int>(MEMORY_STEPS));
    }

    bool m_haveLast = false;
    bool m_lastKept = false;
    double m_starX = 0., m_starY = 0.;
    double m_fieldX = 0., m_fieldY = 0.;
    unsigned int m_steps = 0;
    unsigned int m_noiseSteps = 0;
    double m_starStepSq = 0.;
    double m_fieldStepSq = 0.;
    double m_variance = 0.;
};

#endif // STAR_NOISE_H_INCLUDED
