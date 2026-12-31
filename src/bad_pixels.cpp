/*
 *  bad_pixels.cpp
 *  PHD Guiding
 *
 *  See bad_pixels.h.
 */

#include "bad_pixels.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <tuple>

bool BadPx::operator<(const BadPx& rhs) const
{
    return std::tie(v, y, x) < std::tie(rhs.v, rhs.y, rhs.x);
}

namespace
{
const double FLOOR_SIGMAS = 5.0;
// The coarsest step between pixel values, a 10-bit camera's sent as 16 bits. A larger one is not a step: the only
// pixels that differ are defects.
const int MAX_STEP = 64;
const int MAX_CLIP_ROUNDS = 50;

// How many pixels there are at each distance from the median around them
typedef std::vector<unsigned int> Histogram;

// The median distance, for the count pixels in the histogram
int MedianDistance(const Histogram& histogram, unsigned int count)
{
    unsigned int seen = 0;
    int distance = 0;
    while ((seen += histogram[distance]) <= count / 2)
        ++distance;
    return distance;
}

// The RMS distance of the pixels within limit
double RmsWithin(const Histogram& histogram, double limit)
{
    const int last = static_cast<int>(std::min(limit, static_cast<double>(histogram.size() - 1)));
    double sum = 0.0;
    double count = 0.0;
    for (int distance = 0; distance <= last; distance++)
    {
        const double n = histogram[distance];
        sum += n * distance * distance;
        count += n;
    }
    return count > 0.0 ? std::sqrt(sum / count) : 0.0;
}
} // namespace

int NoiseFloor(const unsigned short *dark, const unsigned short *filtered, int count)
{
    Histogram histogram(65536);
    for (int i = 0; i < count; i++)
        ++histogram[std::abs(static_cast<int>(dark[i]) - static_cast<int>(filtered[i]))];

    const auto nonZero = std::find_if(histogram.begin() + 1, histogram.end(), [](unsigned int n) { return n > 0; });
    if (nonZero == histogram.end())
        return 0;
    const int step = std::min(static_cast<int>(nonZero - histogram.begin()), MAX_STEP);

    // The median is not moved by the defects, but it is coarse when the noise is a few steps, and 0 when most pixels
    // have the value around them (an 8-bit camera): the noise is under one step then. So it is only the start, and
    // the RMS of the pixels within 5 sigma, repeated until it settles, is the noise.
    const int median = MedianDistance(histogram, count);
    double sigma = median > 0 ? 1.4826 * median : step;
    for (int round = 0; round < MAX_CLIP_ROUNDS; round++)
    {
        const double clipped = RmsWithin(histogram, FLOOR_SIGMAS * sigma);
        if (clipped == sigma)
            break;
        sigma = clipped;
    }
    return std::max(step, static_cast<int>(FLOOR_SIGMAS * sigma));
}

void FindBadPixels(const unsigned short *dark, const unsigned short *filtered, int width, int height, int thresh,
                   BadPxList *cold, BadPxList *hot)
{
    cold->clear();
    hot->clear();

    for (int y = 0; y < height; y++)
    {
        for (int x = 0; x < width; x++)
        {
            const int v = static_cast<int>(*dark++) - static_cast<int>(*filtered++);
            if (v > thresh)
                hot->push_back(BadPx { static_cast<unsigned short>(x), static_cast<unsigned short>(y), v });
            else if (-v > thresh)
                cold->push_back(BadPx { static_cast<unsigned short>(x), static_cast<unsigned short>(y), -v });
        }
    }

    std::sort(cold->begin(), cold->end());
    std::sort(hot->begin(), hot->end());
}

BadPxList::const_iterator FirstAtThreshold(const BadPxList& pixels, int thresh)
{
    // (0, 0) comes before every other pixel with the same v
    return std::lower_bound(pixels.begin(), pixels.end(), BadPx { 0, 0, thresh });
}
