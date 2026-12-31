/*
 *  bad_pixels.cpp
 *  PHD Guiding
 *
 *  See bad_pixels.h.
 */

#include "bad_pixels.h"

#include <algorithm>
#include <tuple>

bool BadPx::operator<(const BadPx& rhs) const
{
    return std::tie(v, y, x) < std::tie(rhs.v, rhs.y, rhs.x);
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
