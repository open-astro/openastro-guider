// Software binning (src/bin_pixels.h, #356) against a direct calculation. The source and the binned picture are vectors
// of exactly the size the caller (GuideCamera::Capture) allocates, so a read or write past either one is an
// AddressSanitizer report.

#include "bin_pixels.h"

#include <gtest/gtest.h>

#include <random>
#include <vector>

namespace
{
template<typename T>
std::vector<T> RandomPicture(int width, int height)
{
    std::mt19937 rng(356);
    std::vector<T> picture(static_cast<size_t>(width) * height);
    for (T& pixel : picture)
        pixel = static_cast<T>(rng());
    return picture;
}

template<typename T>
void CheckBinning(int width, int height, int binning)
{
    SCOPED_TRACE(testing::Message() << width << "x" << height << " bin " << binning << ", " << sizeof(T) << " byte pixels");
    const std::vector<T> src = RandomPicture<T>(width, height);
    const int dstWidth = width / binning;
    const int dstHeight = height / binning;

    std::vector<T> binned(static_cast<size_t>(dstWidth) * dstHeight);
    BinPixels(binned.data(), src.data(), width, height, binning);

    for (int y = 0; y < dstHeight; y++)
    {
        for (int x = 0; x < dstWidth; x++)
        {
            unsigned int sum = 0;
            for (int sy = y * binning; sy < (y + 1) * binning; sy++)
                for (int sx = x * binning; sx < (x + 1) * binning; sx++)
                    sum += src.at(static_cast<size_t>(sy) * width + sx);
            ASSERT_EQ(binned[static_cast<size_t>(y) * dstWidth + x], sum / (binning * binning)) << "at " << x << "," << y;
        }
    }
}
} // namespace

TEST(BinPixels, MatchesTheDirectCalculationAtEverySize)
{
    for (int binning = 1; binning <= 4; binning++)
    {
        for (int width = 12; width <= 17; width++)
        {
            for (int height = 12; height <= 17; height++)
            {
                CheckBinning<unsigned short>(width, height, binning);
                CheckBinning<unsigned char>(width, height, binning);
            }
        }
    }
}

TEST(BinPixels, PictureSmallerThanABlockGivesNothing)
{
    const std::vector<unsigned short> src(3 * 3, 1);
    unsigned short guard = 7;
    BinPixels(&guard, src.data(), 3, 3, 4);
    EXPECT_EQ(guard, 7);
}

TEST(BinPixels, SaturatedBlockStaysSaturated)
{
    const std::vector<unsigned short> src(5 * 5, 65535);
    unsigned short binned = 0;
    BinPixels(&binned, src.data(), 5, 5, 4);
    EXPECT_EQ(binned, 65535);
}
