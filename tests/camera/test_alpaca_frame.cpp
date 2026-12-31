// Where the pixels of an Alpaca camera's picture go in the frame (src/alpaca_frame.cpp): the check on a picture
// taken after the camera's region could not be set (#347), and the placement of a full frame and of a subframe.
// And the [x][y] order of a JSON ImageArray, read with the real parser (#356).

#include "alpaca_frame.h"
#include "json_parser.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using AlpacaFrame::IsOwnFullSize;
using AlpacaFrame::IsWholeFrame;
using AlpacaFrame::Target;

TEST(AlpacaFrame, KnownFullSizeMustMatch)
{
    EXPECT_TRUE(IsWholeFrame(640, 480, 640, 480, true));
    EXPECT_FALSE(IsWholeFrame(31, 31, 640, 480, true)); // the last subframe
    EXPECT_FALSE(IsWholeFrame(31, 480, 640, 480, true)); // NumX failed: a mix of the two regions
    EXPECT_FALSE(IsWholeFrame(640, 31, 640, 480, true));
    EXPECT_FALSE(IsWholeFrame(1280, 960, 640, 480, true));
}

TEST(AlpacaFrame, EstimatedFullSizeAllowsTheCamerasRounding)
{
    // 1936 x 1096 at bin 3 is estimated as 645 x 365; the camera sends a width that is a multiple of 8
    EXPECT_TRUE(IsWholeFrame(640, 364, 645, 365, false));
    EXPECT_TRUE(IsWholeFrame(645, 365, 645, 365, false));
    EXPECT_TRUE(IsWholeFrame(128, 100, 160, 120, false)); // a small sensor with coarse rounding
    EXPECT_FALSE(IsWholeFrame(320, 240, 640, 480, false));
    EXPECT_FALSE(IsWholeFrame(0, 0, 640, 480, false)); // no frame yet
    EXPECT_FALSE(IsWholeFrame(31, 31, 645, 365, false));
    EXPECT_FALSE(IsWholeFrame(31, 365, 645, 365, false));
    EXPECT_FALSE(IsWholeFrame(645, 31, 645, 365, false));
}

TEST(AlpacaFrame, TheCamerasOwnFullSizeIsTakenWhenItCanBeOne)
{
    EXPECT_TRUE(IsOwnFullSize(648, 364, 648, 365, 2)); // the driver rounds it down
    EXPECT_TRUE(IsOwnFullSize(640, 480, 640, 480, 2));
    EXPECT_FALSE(IsOwnFullSize(31, 31, 640, 480, 2)); // left at a subframe (#347)
    EXPECT_FALSE(IsOwnFullSize(1280, 960, 640, 480, 2)); // still in the pixels of bin 1
    EXPECT_FALSE(IsOwnFullSize(320, 240, 426, 320, 3)); // still in those of bin 4, now bin 3
    EXPECT_FALSE(IsOwnFullSize(480, 270, 640, 360, 3));
    EXPECT_FALSE(IsOwnFullSize(640, 960, 640, 480, 2));
    EXPECT_FALSE(IsOwnFullSize(0, 0, 0, 0, 2));
    EXPECT_FALSE(IsOwnFullSize(1240, 930, 1280, 960, 1)); // another program's region: bin 1 rounds nothing
}

namespace
{
// An 8 x 6 frame of zeros written with a w x h picture whose pixel (x, y) is 100 + 10 * y + x
std::vector<unsigned short> Write(int w, int h, int originX, int originY, int left, int top, int right, int bottom)
{
    std::vector<unsigned short> frame(8 * 6, 0);
    const Target target { frame.data(), 8, originX, originY, left, top, right, bottom };
    for (int x = 0; x < w; x++)
        for (int y = 0; y < h; y++)
            target.Put(x, y, 100 + 10 * y + x);
    return frame;
}
} // namespace

TEST(AlpacaFrame, FullFrameIsWrittenWhole)
{
    const auto frame = Write(8, 6, 0, 0, 0, 0, 8, 6);
    for (int y = 0; y < 6; y++)
        for (int x = 0; x < 8; x++)
            EXPECT_EQ(frame[y * 8 + x], 100 + 10 * y + x) << x << "," << y;
}

TEST(AlpacaFrame, SubframeLandsInItsRegion)
{
    // the region 3 x 2 at (4, 1), sent alone, and the same region kept from a whole frame
    const auto alone = Write(3, 2, 4, 1, 4, 1, 7, 3);
    const auto whole = Write(8, 6, 0, 0, 4, 1, 7, 3);
    for (int y = 0; y < 6; y++)
    {
        for (int x = 0; x < 8; x++)
        {
            const bool inside = x >= 4 && x < 7 && y >= 1 && y < 3;
            EXPECT_EQ(alone[y * 8 + x], inside ? 100 + 10 * (y - 1) + (x - 4) : 0) << x << "," << y;
            EXPECT_EQ(whole[y * 8 + x], inside ? 100 + 10 * y + x : 0) << x << "," << y;
        }
    }
}

namespace
{
// The ImageArray an Alpaca server sends for a picture given by its pixel function: an array of columns
template<typename F>
std::string ImageArrayJson(int width, int height, F pixel)
{
    std::string json = "[";
    for (int x = 0; x < width; x++)
    {
        json += x ? ",[" : "[";
        for (int y = 0; y < height; y++)
            json += (y ? "," : "") + std::to_string(pixel(x, y));
        json += "]";
    }
    return json + "]";
}

int StarAt20_41(int x, int y)
{
    return x == 20 && y == 41 ? 40000 : 800;
}
} // namespace

class AlpacaFrameJson : public testing::TestWithParam<std::pair<int, int>>
{
};

TEST_P(AlpacaFrameJson, StarOffTheDiagonalStaysInPlace)
{
    const auto [width, height] = GetParam();
    JsonParser parser;
    ASSERT_TRUE(parser.Parse(ImageArrayJson(width, height, StarAt20_41)));

    int w = 0, h = 0;
    ASSERT_TRUE(AlpacaFrame::JsonImageSize(parser.Root(), &w, &h));
    ASSERT_EQ(w, width);
    ASSERT_EQ(h, height);

    std::vector<unsigned short> frame(width * height, 0);
    AlpacaFrame::PutJsonImage(parser.Root(), Target { frame.data(), width, 0, 0, 0, 0, width, height });
    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++)
            ASSERT_EQ(frame[y * width + x], StarAt20_41(x, y)) << x << "," << y;
}

INSTANTIATE_TEST_SUITE_P(Shapes, AlpacaFrameJson,
                         testing::Values(std::pair(64, 64), std::pair(48, 64),
                                         std::pair(64, 48))); // square, portrait, landscape

TEST(AlpacaFrameJsonArray, SubframeLandsInItsRegion)
{
    JsonParser parser;
    ASSERT_TRUE(parser.Parse(std::string("[[1,2],[3,4],[5,6.0]]"))); // 3 columns of 2 rows
    std::vector<unsigned short> frame(8 * 6, 0);
    AlpacaFrame::PutJsonImage(parser.Root(), Target { frame.data(), 8, 4, 1, 4, 1, 7, 3 });
    EXPECT_EQ(std::vector<unsigned short>(&frame[1 * 8 + 3], &frame[1 * 8 + 8]),
              (std::vector<unsigned short> { 0, 1, 3, 5, 0 }));
    EXPECT_EQ(std::vector<unsigned short>(&frame[2 * 8 + 3], &frame[2 * 8 + 8]),
              (std::vector<unsigned short> { 0, 2, 4, 6, 0 }));
}

TEST(AlpacaFrameJsonArray, NotATwoDimensionalArray)
{
    for (const char *json : { "[]", "[1,2,3]", "[[]]" })
    {
        JsonParser parser;
        ASSERT_TRUE(parser.Parse(std::string(json)));
        int w = 0, h = 0;
        EXPECT_FALSE(AlpacaFrame::JsonImageSize(parser.Root(), &w, &h)) << json;
    }
}
