/*
 *  alpaca_frame.h
 *  PHD Guiding
 *
 *  Where the pixels of a picture an Alpaca camera sent go in the guider's frame.
 *  Kept free of wx so it can be unit tested (tests/camera/test_alpaca_frame.cpp).
 */

#ifndef ALPACA_FRAME_H_INCLUDED
#define ALPACA_FRAME_H_INCLUDED

namespace AlpacaFrame
{
// Whether a width x height picture is the whole frame (#347). With the full size known from an earlier frame it must
// match. An estimated one (the sensor size divided by the binning) may be some pixels more than the camera's own
// rounding gives, so then three quarters of it each way is enough: a guiding subframe is far smaller.
bool IsWholeFrame(int width, int height, int fullWidth, int fullHeight, bool fullSizeKnown);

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
}

#endif
