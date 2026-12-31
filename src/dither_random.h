/*
 *  dither_random.h
 *  PHD Guiding
 *
 *  The offsets of a random dither (DITHER_RANDOM in MyFrame::Dither): RA, and
 *  Dec unless the dither is RA only, each uniform in [-amount, +amount].
 *  Each generator has its own std::mt19937, seeded from std::random_device
 *  when default-constructed, so a daemon start does not repeat the last
 *  start's dithers (#173); tests inject a seed for a fixed sequence.
 *  DitherOffset keeps their sum near the start (#358): each one starts from the
 *  last, so without it they wander off further and further.
 *  Kept free of wx so it can be unit tested (tests/guiding/test_dither_random.cpp).
 */

#ifndef DITHER_RANDOM_H_INCLUDED
#define DITHER_RANDOM_H_INCLUDED

#include <cstdint>
#include <random>

class DitherRandom
{
public:
    DitherRandom(); // seeded from std::random_device
    explicit DitherRandom(std::uint32_t seed); // a fixed sequence, for tests

    // Draws RA, then Dec unless raOnly (then *dDec is 0 and nothing is drawn for it)
    void GetDither(double amount, bool raOnly, double *dRa, double *dDec);

private:
    double Unit(); // uniform in [-1, +1], both ends included

    std::mt19937 m_gen;
};

// How far the dithers have moved the lock position from where it was set, in RA/Dec px. Counted from the dithers and
// not from the two positions, so a lock position that follows a comet takes the start along.
class DitherOffset
{
public:
    // A random dither ends at most this many times its amount from the start on each axis. A compromise: with 5 px
    // dithers about 11 % of 100 frames repeat a whole-pixel offset, against 6 % without a limit and 16 % with 2.
    static constexpr double MAX_AMOUNTS = 3.0;

    void Reset() { m_ra = m_dec = 0.; } // the lock position was set: this is the start
    // The dither that was made. Near the frame's edge it can be mirrored, and then end outside the limit; later ones lead
    // back unless the edge mirrors them too.
    void Add(double dRa, double dDec);
    // Turns a dither around on each axis on which it would end outside the limit. Its size stays the same.
    void KeepNear(double amount, double *dRa, double *dDec) const;

private:
    double m_ra = 0.;
    double m_dec = 0.;
};

#endif // DITHER_RANDOM_H_INCLUDED
