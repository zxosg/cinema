#include "indexed_scale.h"
#include "windowed_lcd_surface.h"

using namespace cinema;

static bool CheckWindowedLcd()
{
    unsigned char guarded[2 + 11 * 6];
    const unsigned char frame[] = {1, 2, 3, 0, 4, 5, 6};
    WindowedLcdSurface target = {guarded + 1, 66, 11, 8, 6, 0, 0, 3, 2, LcdEColor256, 9};
    // Test corners and odd origins, including padding and both outside guards.
    for (unsigned int y = 0; y <= 4; ++y)
        for (unsigned int x = 0; x <= 5; ++x)
        {
            for (unsigned int i = 0; i < sizeof(guarded); ++i)
                guarded[i] = 77;
            target.x = x;
            target.y = y;
            if (!CopyWindowedLcdNative(target, 9, frame, sizeof(frame), 4))
                return false;
            for (unsigned int i = 0; i < sizeof(guarded); ++i)
            {
                unsigned char expected = 77;
                if (i > 0 && i < sizeof(guarded) - 1)
                {
                    const unsigned int row = (i - 1) / 11, column = (i - 1) % 11;
                    if (row >= y && row < y + 2 && column >= x && column < x + 3)
                        expected = frame[4 * (row - y) + column - x];
                }
                if (guarded[i] != expected)
                    return false;
            }
        }

    for (unsigned int i = 0; i < sizeof(guarded); ++i)
        guarded[i] = 77;
    if (CopyWindowedLcdNative(target, 10, frame, sizeof(frame), 4) ||
        CopyWindowedLcdNative(target, 9, frame, sizeof(frame) - 1, 4))
        return false;
    target.x = 6;
    if (CopyWindowedLcdNative(target, 9, frame, sizeof(frame), 4))
        return false;
    target.x = 5;
    target.bytes = 65;
    if (CopyWindowedLcdNative(target, 9, frame, sizeof(frame), 4))
        return false;
    target.bytes = 66;
    target.format = LcdUnknown;
    if (CopyWindowedLcdNative(target, 9, frame, sizeof(frame), 4))
        return false;
    for (unsigned int i = 0; i < sizeof(guarded); ++i)
        if (guarded[i] != 77)
            return false;
    return true;
}

int main()
{
    if (!CheckWindowedLcd())
        return 8;
    unsigned char input[256];
    unsigned short pairs[256];
    for (unsigned int i = 0; i < 256; ++i)
    {
        input[i] = i;
        pairs[i] = i * 257;
    }
    unsigned char half[129];
    half[128] = 77;
    HalfIndexedRow(input, half, 128);
    for (unsigned int i = 0; i < 128; ++i)
        if (half[i] != i * 2)
            return 1;
    if (half[128] != 77)
        return 2;

    unsigned short doubled[257];
    doubled[256] = 0xaaaa;
    DoubleIndexedRow(input, doubled, 256, pairs);
    const unsigned char* pixels = reinterpret_cast<const unsigned char*>(doubled);
    for (unsigned int i = 0; i < 512; ++i)
        if (pixels[i] != i / 2)
            return 3;
    if (doubled[256] != 0xaaaa)
        return 4;

    const unsigned char screen[] = {17, 83, 0, 0, 83, 17};
    if (!MatchesDoubledPixel(screen, 4, 0x5311, 0x1153) ||
        MatchesDoubledPixel(screen, 4, 0x1111, 0x1111) ||
        MatchesDoubledPixel(screen, 4, 0x5311, 0x5311))
        return 7;

    unsigned short map[642];
    unsigned char result[642];
    map[641] = 0xaaaa;
    result[641] = 77;
    MakeNearestMap(256, 641, map);
    MapIndexedRow(input, result, 641, map);
    for (unsigned int i = 0; i < 641; ++i)
        if (result[i] != i * 256 / 641)
            return 5;
    return map[641] == 0xaaaa && result[641] == 77 ? 0 : 6;
}
