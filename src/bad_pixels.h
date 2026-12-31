/*
 *  bad_pixels.h
 *  PHD Guiding
 *
 *  The hot and cold pixels of a master dark a defect map is chosen from (DefectMapBuilder).
 *  Kept free of wx so it can be unit tested (tests/image/test_bad_pixels.cpp).
 */

#ifndef BAD_PIXELS_INCLUDED
#define BAD_PIXELS_INCLUDED

#include <vector>

struct BadPx
{
    unsigned short x;
    unsigned short y;
    int v; // how far the pixel is from the median around it, always positive

    // By v, then in picture order, so pixels with the same v stay apart (#351)
    bool operator<(const BadPx& rhs) const;
};

// Sorted, faintest first. A vector, not a set: a dark with few hot pixels has most of the sensor in it, as noise.
typedef std::vector<BadPx> BadPxList;

// How far a pixel of a dark can be from the median around it by noise alone, so a defect is further than this: 5 sigma
// of dark - filtered over count pixels, and at least one step of the picture's values. The noise is measured on that
// difference, not on the dark, whose spread also has its gradient and amp glow in it. Defects do not count as noise.
int NoiseFloor(const unsigned short *dark, const unsigned short *filtered, int count);

// The pixels of a width x height dark more than thresh above (hot) or below (cold) the same pixel of the
// median-filtered dark
void FindBadPixels(const unsigned short *dark, const unsigned short *filtered, int width, int height, int thresh,
                   BadPxList *cold, BadPxList *hot);

// The first pixel with v >= thresh: it and every one after it are the defects at that threshold
BadPxList::const_iterator FirstAtThreshold(const BadPxList& pixels, int thresh);

#endif
