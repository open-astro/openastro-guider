/*
 *  multistar_refine.h
 *  PHD Guiding
 *
 *  The multi-star refine step of GuiderMultiStar::RefineOffset (#142, #343): the
 *  primary star's offset from the lock position is replaced by the offset of the
 *  whole field. Each star's offset is taken from its reference point. The field's
 *  is their median, primary included; stars far from the median by their own noise
 *  are misses, and the SNR-weighted mean of the others is the result, larger or
 *  smaller than the primary's own offset. PHD2, and this code before #343, threw
 *  out stars that moved far from zero and used the mean only when it was the
 *  smaller, which hid up to half of a real shift of the field.
 *
 *  After 10 misses a star gets a new reference point, at its position less the
 *  field's offset, so the field's zero does not move with it. A stabilisation
 *  period after a jump of the primary (over stabilitySigmaX sigma of its
 *  distances, until back at 2 sigma) leaves the primary's offset alone. A lock
 *  position move gives all stars new reference points, less the primary's offset
 *  averaged over REFERENCE_FRAMES, from the frame after the stabilisation ends: it
 *  ends on one where the primary reads close to the lock, which is off on average.
 *  Stars that do not move at all, or not with the
 *  field, are dropped as hot pixels.
 *
 *  The lock position is the primary's, so the others do not outvote it for long.
 *  After MAX_PRIMARY_MISSES misses in a row its own offset is used, and after 10
 *  the others get new references from it: spots that are fixed on the sensor can
 *  outnumber the stars. And the references follow the primary slowly for as long
 *  as it is used, or the field's zero would walk off with a slow field rotation.
 *
 *  Refine works in place on the caller's star list (the primary at index 0) and
 *  is given the star finder, the position check and the Debug log, so it is
 *  tested on plain star records. Kept free of wx so it can be unit tested
 *  (tests/guiding/test_multistar_refine.cpp).
 */

#ifndef MULTISTAR_REFINE_H_INCLUDED
#define MULTISTAR_REFINE_H_INCLUDED

#include "guiding_stats.h"
#include "star_noise.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

namespace multistar_refine
{

using LogFn = std::function<void(const std::string&)>;

// The frame being refined
struct Frame
{
    double primaryX = 0.; // where the primary star was found
    double primaryY = 0.;
    double primarySNR = 0.;
    double offsetX = 0.; // the primary's camera offset from the lock position
    double offsetY = 0.;
    unsigned int maxStars = 0; // the most stars used, the primary included
    double stabilitySigmaX = 0.; // a primary distance over this times its sigma starts a stabilisation
};

// GuiderMultiStar's state carried from frame to frame
struct State
{
    bool stabilizing = false;
    bool lockPositionMoved = false;
    StarNoise primaryNoise;
    unsigned int primaryMissCount = 0; // misses in a row
};

struct Result
{
    bool refined = false; // offsetX/Y replace the primary's offset
    double offsetX = 0.;
    double offsetY = 0.;
    unsigned int starsUsed = 1; // GuiderMultiStar::m_starsUsed
};

// The compact per-star Debug entry "[#n dX,dY,weight,flag] "
std::string StarUse(int starNum, double dX, double dY, double weight, const std::string& flag);
// The closing Debug line when a secondary was averaged
std::string Summary(int validStars, double sumX, double sumY, double oneStarX, double oneStarY);

double Median(std::vector<double> values); // of at least one

constexpr double MAX_STAR_SIGMAS = 4.; // a star further than this from the field is a miss
constexpr double MIN_STAR_SIGMA = 0.02; // px
constexpr unsigned int MAX_PRIMARY_MISSES = 3; // in a row; then the primary's own offset is used
constexpr double REFERENCE_FOLLOW_FRAMES = 200.; // the time constant of the references following the primary

// The star's reference is where it is now, the field being at (fieldX, fieldY) from the lock position. frames: how many
// of the REFERENCE_FRAMES it is averaged over that makes
template<class Star>
void SetReference(Star& star, double fieldX, double fieldY, unsigned int frames)
{
    star.referencePoint.X = star.X;
    star.referencePoint.Y = star.Y;
    star.referenceOffset.X = fieldX;
    star.referenceOffset.Y = fieldY;
    star.referenceFrames = frames;
}

// Star: a GuideStar-like record (X, Y, SNR, referencePoint.X/.Y, referenceOffset.X/.Y,
// referenceFrames, offsetFromPrimary.X/.Y, missCount, zeroCount, wasLost, noise). referencePoint is
// where the star was found when its reference was taken, and referenceOffset the field's offset from
// the lock position there; referenceFrames is REFERENCE_FRAMES once that is averaged, 0 when the lock
// moved and the star has no new reference yet. find(star, x, y, verbose) runs Star::Find around (x, y) and
// updates the star; validPosition(x, y) is GuiderMultiStar::IsValidSecondaryStarPosition.
// distStats holds the primary's distances (GuiderMultiStar::m_primaryDistStats).
template<class Star, class FindFn, class ValidFn>
Result Refine(std::vector<Star>& stars, const Frame& frame, State& state, DescriptiveStats& distStats, FindFn find,
              ValidFn validPosition, const LogFn& log)
{
    Result res;
    double const primaryDistance = hypot(frame.offsetX, frame.offsetY);

    // A frame on which no star is measured: the next one that is does not follow on the last
    auto breakSteps = [&stars, &state]
    {
        state.primaryNoise.Break();
        for (Star& star : stars)
            star.noise.Break();
    };

    distStats.AddValue(primaryDistance);

    if (distStats.GetCount() > 5)
    {
        double const primarySigma = distStats.GetSigma();
        if (!state.stabilizing && primaryDistance > frame.stabilitySigmaX * primarySigma)
        {
            state.stabilizing = true;
            log("MultiStar: large primary error, entering stabilization period\n");
        }
        else if (state.stabilizing)
        {
            if (primaryDistance <= 2 * primarySigma)
            {
                state.stabilizing = false;
                log("MultiStar: exiting stabilization period\n");
                if (state.lockPositionMoved)
                {
                    state.lockPositionMoved = false;
                    log("MultiStar: updating star positions after lock position change\n");
                    breakSteps();
                    for (auto pGS = stars.begin() + 1; pGS != stars.end();)
                    {
                        double expectedX = frame.primaryX + pGS->offsetFromPrimary.X;
                        double expectedY = frame.primaryY + pGS->offsetFromPrimary.Y;
                        bool found;
                        if (validPosition(expectedX, expectedY))
                            found = find(*pGS, expectedX, expectedY, true);
                        else
                            found = find(*pGS, pGS->X, pGS->Y, true);
                        // It gets its new reference on the next frame it is found on. A lost star is looked for at its
                        // offsetFromPrimary location until then
                        pGS->referenceFrames = 0;
                        pGS->wasLost = !found;
                        ++pGS;
                    }
                    return res;
                }
            }
        }
    }
    else
        state.stabilizing = true; // get some data for primary star movement

    if (state.stabilizing || stars.size() < 2 || (frame.offsetX == 0. && frame.offsetY == 0.))
    {
        breakSteps();
        return res;
    }

    // The offset of every star found, the primary first
    struct Measured
    {
        size_t star; // index in stars
        double movedX; // from its reference point
        double movedY;
        double dX; // its offset from the lock position
        double dY;
        double weight;
        StarNoise *noise;
        size_t info; // its Debug entry, an index in info
        bool used;
    };
    std::vector<Measured> measured;
    std::vector<std::string> info(1); // the Debug entries in the order of the list, the primary's only when it is a miss
    measured.push_back({ 0, frame.offsetX, frame.offsetY, frame.offsetX, frame.offsetY, 1., &state.primaryNoise, 0, false });

    size_t i = 1;
    while (i < stars.size() && res.starsUsed < frame.maxStars)
    {
        Star& star = stars[i];
        int const num = static_cast<int>(i);
        bool found;
        if (star.wasLost)
            // Look for it based on its original offset from the primary star
            found = find(star, frame.primaryX + star.offsetFromPrimary.X, frame.primaryY + star.offsetFromPrimary.Y, false);
        else
            // Look for it where we last found it
            found = find(star, star.X, star.Y, false);
        star.wasLost = !found;
        if (!found)
        {
            // star not found in its search region
            info.push_back(StarUse(num, 0, 0, 0, "L"));
            star.noise.Break();
            ++i;
            continue;
        }
        res.starsUsed++;
        if (star.referenceFrames == 0)
        {
            // The first frame since the lock moved. The primary's offset is a start, averaged from here on
            SetReference(star, frame.offsetX, frame.offsetY, 1);
            info.push_back(StarUse(num, 0, 0, 0, "R"));
            ++i;
            continue;
        }

        // Handle zero-counting - suspect results of exactly zero movement from where the reference was taken
        double const movedX = star.X - star.referencePoint.X;
        double const movedY = star.Y - star.referencePoint.Y;
        bool const still = movedX == 0. && movedY == 0.; // on both axes, probably a hot pixel
        if (movedX == 0. || movedY == 0.)
            ++star.zeroCount;
        else if (star.zeroCount > 0)
            --star.zeroCount;
        if (still || star.zeroCount == 5 || (stars.size() > 2 && star.noise.FixedOnSensor()))
        {
            info.push_back(StarUse(num, 0, 0, 0, "DZ"));
            stars.erase(stars.begin() + static_cast<typename std::vector<Star>::difference_type>(i));
            continue; // the next star is at i now
        }

        info.emplace_back();
        measured.push_back({ i, movedX, movedY, movedX + star.referenceOffset.X, movedY + star.referenceOffset.Y,
                             star.SNR / frame.primarySNR, nullptr, info.size() - 1, false });
        ++i;
    }
    for (; i < stars.size(); ++i) // over maxStars, not measured
        stars[i].noise.Break();
    for (Measured& m : measured) // now that no star is erased any more
        if (m.star > 0)
            m.noise = &stars[m.star].noise;

    // The field's offset: the median of all the stars
    std::vector<double> xs, ys;
    for (const Measured& m : measured)
    {
        xs.push_back(m.dX);
        ys.push_back(m.dY);
    }
    double const fieldX = Median(xs);
    double const fieldY = Median(ys);

    // A star is judged by its own noise, or by this frame's spread while that is not known. For noise of sigma on each
    // axis the median distance is 1.1774 sigma.
    std::vector<double> distances;
    for (const Measured& m : measured)
        distances.push_back(hypot(m.dX - fieldX, m.dY - fieldY));
    double spread = Median(distances) / 1.1774;
    if (measured.size() == 2)
        // Both are half their difference away, however large it is: judge it by the primary's own movement. The sigma
        // of a distance is 0.655 of the sigma on each axis.
        spread = distStats.GetSigma() / 0.655;
    for (size_t k = 0; k < measured.size(); k++)
    {
        Measured& m = measured[k];
        double const sigma = std::max(m.noise->Known() ? m.noise->Sigma() : spread, MIN_STAR_SIGMA);
        m.used = distances[k] <= MAX_STAR_SIGMAS * sigma;
    }
    // Two stars are equally far from their median, so it does not say which one is wrong: keep the primary
    if (measured.size() == 2)
        measured[0].used = true;

    int validStars = 0; // secondary stars used
    double sumWeights = 0.;
    double sumX = 0.;
    double sumY = 0.;
    for (const Measured& m : measured)
    {
        if (!m.used)
            continue;
        sumX += m.weight * m.dX;
        sumY += m.weight * m.dY;
        sumWeights += m.weight;
        validStars += m.star > 0;
    }
    double const meanX = sumWeights > 0. ? sumX / sumWeights : frame.offsetX;
    double const meanY = sumWeights > 0. ? sumY / sumWeights : frame.offsetY;

    bool const primaryUsed = measured[0].used;
    bool const primaryOutvoted = !primaryUsed && state.primaryMissCount >= 10; // this is the 11th in a row
    for (Measured& m : measured)
    {
        bool const primary = m.star == 0;
        unsigned int& missCount = primary ? state.primaryMissCount : stars[m.star].missCount;
        m.noise->Add(m.movedX, m.movedY, fieldX, fieldY, frame.offsetX, frame.offsetY, m.used);
        std::string flag = "U";
        if (!primary && primaryUsed)
        {
            // The mean of the star's difference from the primary over the first frames becomes zero, and follows it slowly
            // from there. A shift of the whole field does not change the difference.
            Star& star = stars[m.star];
            double frames = REFERENCE_FOLLOW_FRAMES;
            if (m.used && star.referenceFrames < REFERENCE_FRAMES)
                frames = ++star.referenceFrames;
            star.referenceOffset.X -= (m.dX - frame.offsetX) / frames;
            star.referenceOffset.Y -= (m.dY - frame.offsetY) / frames;
        }
        if (!primary && primaryOutvoted)
        {
            // The primary's reference is the lock position, so it is the others' that are wrong
            SetReference(stars[m.star], frame.offsetX, frame.offsetY, 1);
            m.noise->Clear();
            missCount = 0;
            flag = "R";
        }
        else if (m.used)
        {
            if (primary)
                missCount = 0;
            else if (missCount > 0)
                --missCount;
        }
        else if (++missCount > 10)
        {
            // Its reference or its noise is wrong: take both again
            if (!primary)
                SetReference(stars[m.star], meanX, meanY, REFERENCE_FRAMES);
            m.noise->Clear();
            missCount = 0;
            flag = "R";
        }
        else
            flag = "M" + std::to_string(missCount);
        if (!primary || !m.used)
            info[m.info] = StarUse(static_cast<int>(m.star), m.dX, m.dY, m.used ? m.weight : 0., flag);
    }

    std::string secondaryInfo = "MultiStar: ";
    for (const std::string& s : info)
        secondaryInfo += s;
    log(secondaryInfo + "\n");

    if (primaryOutvoted || state.primaryMissCount > MAX_PRIMARY_MISSES)
        log("MultiStar: the primary star is far from the others for too long, using its own offset\n");
    else if (validStars > 0)
    {
        res.offsetX = meanX;
        res.offsetY = meanY;
        res.refined = true;
        log(Summary(validStars, res.offsetX, res.offsetY, frame.offsetX, frame.offsetY));
    }

    return res;
}

} // namespace multistar_refine

#endif // MULTISTAR_REFINE_H_INCLUDED
