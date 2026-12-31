/*
 *  alpaca_frame.cpp
 *  PHD Guiding
 *
 *  See alpaca_frame.h.
 */

#include "alpaca_frame.h"
#include "json_parser.h"

namespace AlpacaFrame
{
bool IsWholeFrame(int width, int height, int fullWidth, int fullHeight, bool fullSizeKnown)
{
    if (fullSizeKnown)
        return width == fullWidth && height == fullHeight;
    return width >= fullWidth * 3 / 4 && height >= fullHeight * 3 / 4;
}

bool IsOwnFullSize(int numX, int numY, int estimatedWidth, int estimatedHeight, int binning)
{
    return binning > 1 && numX > 0 && numY > 0 && numX <= estimatedWidth && numY <= estimatedHeight &&
        numX >= estimatedWidth * 9 / 10 && numY >= estimatedHeight * 9 / 10;
}

static int CountElements(const json_value *array)
{
    int count = 0;
    json_for_each(elem, array)
    {
        count++;
    }
    return count;
}

bool JsonImageSize(const json_value *value, int *width, int *height)
{
    const json_value *firstColumn = value->first_child;
    if (!firstColumn || firstColumn->type != JSON_ARRAY)
        return false;
    *width = CountElements(value);
    *height = CountElements(firstColumn);
    return *height > 0;
}

static int PixelValue(const json_value *elem)
{
    switch (elem->type)
    {
    case JSON_INT:
        return elem->int_value;
    case JSON_FLOAT:
        return static_cast<int>(elem->float_value);
    default:
        return 0;
    }
}

void PutJsonImage(const json_value *value, const Target& target)
{
    int x = 0;
    json_for_each(column, value)
    {
        int y = 0;
        json_for_each(elem, column) target.Put(x, y++, PixelValue(elem));
        ++x;
    }
}
}
