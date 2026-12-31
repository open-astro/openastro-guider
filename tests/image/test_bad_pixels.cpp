// The hot and cold pixels a defect map is chosen from (src/bad_pixels.cpp, #351): pixels with the same value are each
// kept, and a threshold still selects by value alone.

#include "bad_pixels.h"

#include <gtest/gtest.h>

#include <set>
#include <utility>
#include <vector>

namespace
{
const int WIDTH = 320;
const int HEIGHT = 240;
const int BACKGROUND = 1000;
const int THRESH = 50;

struct Dark
{
    std::vector<unsigned short> pixels = std::vector<unsigned short>(WIDTH * HEIGHT, BACKGROUND);
    std::vector<unsigned short> filtered = pixels; // the median of a flat dark with lone defects is its background
    BadPxList cold, hot;

    void Find() { FindBadPixels(pixels.data(), filtered.data(), WIDTH, HEIGHT, THRESH, &cold, &hot); }
};

typedef std::set<std::pair<int, int>> Points;

Points From(BadPxList::const_iterator it, const BadPxList& list)
{
    Points points;
    for (; it != list.end(); ++it)
        points.emplace(it->x, it->y);
    return points;
}

// 2000 defects, sign * (100, 200, ... 100 * values) from the background; returns those at least minValue away
Points Plant(Dark& dark, int values, int sign, int minValue)
{
    Points planted;
    for (int i = 0; i < 2000; i++)
    {
        const int at = i * 37 + 11; // no two the same: 2000 * 37 is less than the number of pixels
        const int value = 100 * (1 + i % values);
        dark.pixels[at] = static_cast<unsigned short>(BACKGROUND + sign * value);
        if (value >= minValue)
            planted.emplace(at % WIDTH, at / WIDTH);
    }
    return planted;
}
} // namespace

TEST(BadPixels, HotPixelsOfTheSameValueAreAllFound)
{
    for (int values : { 1, 16, 64 })
    {
        Dark dark;
        const Points planted = Plant(dark, values, +1, 0);
        ASSERT_EQ(planted.size(), 2000u);
        dark.Find();
        EXPECT_EQ(dark.hot.size(), 2000u) << values << " values";
        EXPECT_EQ(From(dark.hot.begin(), dark.hot), planted) << values << " values";
        EXPECT_TRUE(dark.cold.empty());
    }
}

TEST(BadPixels, ColdPixelsOfTheSameValueAreAllFound)
{
    Dark dark;
    const Points planted = Plant(dark, 8, -1, 0);
    dark.Find();
    EXPECT_EQ(From(dark.cold.begin(), dark.cold), planted);
    EXPECT_TRUE(dark.hot.empty());
}

TEST(BadPixels, ThresholdSelectsByValueAlone)
{
    // at a value that pixels have, just under it and just over it; under every value, and over every value
    for (int thresh : { 0, 799, 800, 801, 1600, 1601 })
    {
        Dark dark;
        const Points wanted = Plant(dark, 16, +1, thresh);
        dark.Find();
        EXPECT_EQ(From(FirstAtThreshold(dark.hot, thresh), dark.hot), wanted) << "threshold " << thresh;
    }
}

TEST(BadPixels, OnlyPixelsOverTheThresholdAreCandidates)
{
    Dark dark;
    dark.pixels[0] = BACKGROUND + THRESH;
    dark.pixels[1] = BACKGROUND + THRESH + 1;
    dark.pixels[2] = BACKGROUND - THRESH;
    dark.pixels[3] = BACKGROUND - THRESH - 1;
    dark.Find();
    EXPECT_EQ(From(dark.hot.begin(), dark.hot), (Points { { 1, 0 } }));
    EXPECT_EQ(From(dark.cold.begin(), dark.cold), (Points { { 3, 0 } }));
}
