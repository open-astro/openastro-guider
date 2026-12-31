/*
 *  bin_pixels.h
 *  PHD Guiding
 *
 *  Software binning of a camera picture.
 *  Kept free of wx so it can be unit tested (tests/image/test_bin_pixels.cpp).
 */

#ifndef BIN_PIXELS_INCLUDED
#define BIN_PIXELS_INCLUDED

// Writes the mean, rounded down, of each binning x binning block of the width x height picture src to dst, which holds
// (width / binning) x (height / binning) pixels. Columns and rows left over at the right and the bottom are dropped.
template<typename T>
void BinPixels(T *dst, const T *src, int width, int height, int binning)
{
    const int dstWidth = width / binning;
    const int dstHeight = height / binning;
    const unsigned int blockSize = binning * binning;

    for (int y = 0; y < dstHeight; y++)
    {
        for (int x = 0; x < dstWidth; x++)
        {
            const T *row = src + y * binning * width + x * binning;
            unsigned int sum = 0;
            for (int j = 0; j < binning; j++, row += width)
                for (int i = 0; i < binning; i++)
                    sum += row[i];
            *dst++ = static_cast<T>(sum / blockSize);
        }
    }
}

#endif
