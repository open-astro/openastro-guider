/*
 *  alpaca_frame.cpp
 *  PHD Guiding
 *
 *  See alpaca_frame.h.
 */

#include "alpaca_frame.h"

namespace AlpacaFrame
{
bool IsWholeFrame(int width, int height, int fullWidth, int fullHeight, bool fullSizeKnown)
{
    if (fullSizeKnown)
        return width == fullWidth && height == fullHeight;
    return width >= fullWidth * 3 / 4 && height >= fullHeight * 3 / 4;
}
}
