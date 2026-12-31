// Where the pixels of an Alpaca camera's picture go in the frame (src/alpaca_frame.cpp): the check on a picture
// taken after the camera's region could not be set (#347), and the placement of a full frame and of a subframe.

#include "alpaca_frame.h"

#include <gtest/gtest.h>

#include <vector>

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
