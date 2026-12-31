// The hot and cold pixels a defect map is chosen from (src/bad_pixels.cpp, #351): pixels with the same value are each
// kept, and a threshold still selects by value alone. And the noise floor under every threshold: noise is not taken for
// defects, and defects are not taken for noise.

#include "bad_pixels.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <random>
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

namespace
{
// The dark a camera gives for a background: Gaussian noise, each frame rounded to a multiple of step, and the mean of
// the frames rounded down, as capture_master_dark_frame makes it. The filtered dark is the background itself.
template<typename F>
Dark NoisyDark(F background, double sigma, int step = 1, int frames = 1)
{
    Dark dark;
    std::mt19937 rng(351);
    std::normal_distribution<double> noise(0.0, 1.0);
    for (int i = 0; i < WIDTH * HEIGHT; i++)
    {
        const double level = background(i % WIDTH, i / WIDTH);
        int sum = 0;
        for (int frame = 0; frame < frames; frame++)
            sum += static_cast<int>(std::lround((level + sigma * noise(rng)) / step)) * step;
        dark.pixels[i] = static_cast<unsigned short>(sum / frames);
        dark.filtered[i] = static_cast<unsigned short>(std::lround(level / step) * step);
    }
    return dark;
}

double Flat(int, int)
{
    return BACKGROUND;
}

int FloorOf(const Dark& dark)
{
    return NoiseFloor(dark.pixels.data(), dark.filtered.data(), WIDTH * HEIGHT);
}

// The defects found with no other threshold than the noise floor
Points FindAboveFloor(Dark& dark)
{
    FindBadPixels(dark.pixels.data(), dark.filtered.data(), WIDTH, HEIGHT, FloorOf(dark), &dark.cold, &dark.hot);
    Points found = From(dark.hot.begin(), dark.hot);
    found.merge(From(dark.cold.begin(), dark.cold));
    return found;
}

// count hot pixels, value above what the dark has there
Points AddHot(Dark& dark, int count, int value)
{
    Points planted;
    for (int i = 0; i < count; i++)
    {
        const int at = i * 37 + 11;
        dark.pixels[at] = static_cast<unsigned short>(dark.pixels[at] + value);
        planted.emplace(at % WIDTH, at / WIDTH);
    }
    return planted;
}

// Every planted pixel is found, and at most maxFalse others
void ExpectFound(Dark& dark, const Points& planted, size_t maxFalse = 5)
{
    const Points found = FindAboveFloor(dark);
    EXPECT_TRUE(std::includes(found.begin(), found.end(), planted.begin(), planted.end()));
    EXPECT_LE(found.size(), planted.size() + maxFalse) << "floor " << FloorOf(dark);
}
} // namespace

TEST(NoiseFloor, PureNoiseHasNoDefects)
{
    for (double sigma : { 2.0, 15.0, 200.0 })
    {
        Dark dark = NoisyDark(Flat, sigma);
        EXPECT_NEAR(FloorOf(dark), 5 * sigma, 0.05 * 5 * sigma + 1);
        ExpectFound(dark, Points());
    }
}

TEST(NoiseFloor, HotPixelsInNoiseAreFound)
{
    for (int count : { 20, 2000 }) // 2000 is 2.6% of the picture
    {
        Dark dark = NoisyDark(Flat, 15.0);
        ExpectFound(dark, AddHot(dark, count, 200));
    }
}

TEST(NoiseFloor, GradientAndGlowAreNotNoise)
{
    // each spreads the dark's own values far more than its noise does
    const auto gradient = [](int x, int) { return 1000.0 + 5.0 * x; };
    const auto glow = [](int x, int y) { return 1000.0 + 8000.0 * std::exp(-(std::pow(WIDTH - x, 2) + y * y) / 5000.0); };
    Dark sloped = NoisyDark(gradient, 15.0);
    ExpectFound(sloped, AddHot(sloped, 200, 200));
    Dark glowing = NoisyDark(glow, 15.0);
    ExpectFound(glowing, AddHot(glowing, 200, 200));
}

TEST(NoiseFloor, NoiseUnderOneStep)
{
    // most pixels are at their median, so the median distance is 0
    struct
    {
        double sigma;
        int step;
        int frames;
        int hot;
        size_t maxFalse;
    } const darks[] = {
        { 0.2, 1, 1, 5, 5 }, // an 8-bit camera
        { 0.4, 1, 1, 5, 5 },
        { 0.7, 1, 1, 10, 5 },
        { 3.5, 16, 1, 100, 5 }, // a 12-bit camera, its values times 16
        // and the mean of 3 frames: all 3 round the same way for 0.03% of the pixels, far more than Gaussian noise has
        // at 5 sigma, so these stay
        { 5.0, 16, 3, 100, 40 },
        { 14.0, 64, 1, 400, 5 }, // 10 bits
    };
    for (const auto& d : darks)
    {
        SCOPED_TRACE(testing::Message() << "sigma " << d.sigma << " step " << d.step << " frames " << d.frames);
        Dark dark = NoisyDark([&](int, int) { return 16.0 * d.step; }, d.sigma, d.step, d.frames);
        ExpectFound(dark, AddHot(dark, 300, d.hot), d.maxFalse);
    }
}

TEST(NoiseFloor, NoNoiseAtAll)
{
    Dark flat;
    EXPECT_EQ(FloorOf(flat), 0);
    EXPECT_TRUE(FindAboveFloor(flat).empty());

    Dark hot;
    ExpectFound(hot, AddHot(hot, 2000, 1000)); // all the same: not a step of the values
}
