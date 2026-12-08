#ifndef CINEMA_WINDOWED_LCD_SURFACE_H
#define CINEMA_WINDOWED_LCD_SURFACE_H

namespace cinema
{
enum LcdPixelFormat { LcdUnknown, LcdEColor256 };

struct WindowedLcdSurface
{
    unsigned char* pixels;
    unsigned long bytes, pitch;
    unsigned int screenWidth, screenHeight;
    unsigned int x, y, width, height;
    LcdPixelFormat format;
    unsigned int generation;
};

// The caller must own the complete destination rectangle for the duration
// of the copy. A matching geometry generation does not establish ownership.
// The source and destination must be disjoint.
inline bool ValidWindowedLcd(const WindowedLcdSurface& target, unsigned int generation)
{
    return target.pixels && generation == target.generation &&
        target.format == LcdEColor256 && target.width && target.height &&
        target.pitch && target.pitch >= target.screenWidth &&
        target.screenHeight <= target.bytes / target.pitch &&
        target.x <= target.screenWidth && target.width <= target.screenWidth - target.x &&
        target.y <= target.screenHeight && target.height <= target.screenHeight - target.y;
}

inline bool CopyWindowedLcdNative(const WindowedLcdSurface& target,
                                  unsigned int generation, const unsigned char* source,
                                  unsigned long sourceBytes, unsigned long sourcePitch)
{
    if (!ValidWindowedLcd(target, generation) || !source ||
        sourcePitch < target.width || sourceBytes < target.width ||
        target.height - 1 > (sourceBytes - target.width) / sourcePitch)
        return false;

    for (unsigned int row = 0; row < target.height; ++row)
    {
        unsigned char* output = target.pixels + (target.y + row) * target.pitch + target.x;
        const unsigned char* input = source + row * sourcePitch;
        for (unsigned int column = 0; column < target.width; ++column)
            output[column] = input[column];
    }
    return true;
}
}

#endif
