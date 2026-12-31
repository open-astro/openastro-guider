/*
 *  alpaca_frame.h
 *  PHD Guiding
 *
 *  Where the pixels of a picture an Alpaca camera sent go in the guider's frame.
 *  Kept free of wx so it can be unit tested (tests/camera/test_alpaca_frame.cpp).
 */

#ifndef ALPACA_FRAME_H_INCLUDED
#define ALPACA_FRAME_H_INCLUDED

struct json_value;

namespace AlpacaFrame
{
// Whether a width x height picture is the whole frame (#347). With the full size known from an earlier frame it must
// match. An estimated one (the sensor size divided by the binning) may be some pixels more than the camera's own
// rounding gives, so then three quarters of it each way is enough: a guiding subframe is far smaller.
bool IsWholeFrame(int width, int height, int fullWidth, int fullHeight, bool fullSizeKnown);

// Whether a camera's own NumX and NumY, read before a region was set, are its full frame: some drivers round it down and
// refuse a larger one. Not when they are a guiding subframe it was left at, or still in the pixels of another binning:
// bin 4's are three quarters of bin 3's, so the limit is tighter than IsWholeFrame's. At bin 1 there is nothing to round:
// a smaller size is a region that another program left.
bool IsOwnFullSize(int numX, int numY, int estimatedWidth, int estimatedHeight, int binning);

// The frame a picture is written to: pixel (0, 0) of the picture is (originX, originY) of the frame, and only the
// frame's pixels from (left, top) up to, not including, (right, bottom) are written.
struct Target
{
    unsigned short *frame;
    int frameWidth;
    int originX, originY;
    int left, top, right, bottom;

    void Put(int x, int y, int value) const
    {
        x += originX;
        y += originY;
        if (x >= left && x < right && y >= top && y < bottom)
            frame[y * frameWidth + x] = static_cast<unsigned short>(value);
    }
};

// A JSON ImageArray is an array of columns: element [x][y] is the pixel in column x and row y, whatever the shape of
// the picture (ASCOM ICameraV3 ImageArray, #356).

// The size of the picture in value, the ImageArray's Value. False when it is not a two-dimensional array or is empty.
bool JsonImageSize(const json_value *value, int *width, int *height);

// Puts the pixels of value in the frame.
void PutJsonImage(const json_value *value, const Target& target);
}

#endif
