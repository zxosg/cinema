#include "cinepak.h"
#include "palette_render.h"

#include <cstring>

using namespace cinema;

// One V1 block and one V4 block with four different vectors.
static const CinepakByte picture[] = {
    0, 0, 0, 63, 0, 8, 0, 4, 0, 1,
    0x10, 0, 0, 53, 0, 0, 0, 0, 0, 4, 0, 8,
    0x26, 0, 0, 8, 60, 84, 108, 124,
    0x24, 0, 0, 20, 12, 24, 36, 48, 76, 80, 85, 90,
    110, 125, 130, 140, 180, 191, 207, 220,
    0x30, 0, 0, 13, 0x40, 0, 0, 0, 0, 0, 1, 2, 3
};

static const CinepakByte unchanged[] = {
    0, 0, 0, 30, 0, 8, 0, 4, 0, 1,
    0x11, 0, 0, 20, 0, 0, 0, 0, 0, 4, 0, 8,
    0x31, 0, 0, 8, 0, 0, 0, 0
};

int main()
{
    const PalettePattern coverage = { 7, 42, 8, 1 };
    unsigned total2 = 0, total4 = 0;
    for (unsigned y = 0; y < 4; ++y)
        for (unsigned x = 0; x < 4; ++x)
        {
            total2 += BayerPixel(coverage, PaletteBayer2, x, y) == 42;
            total4 += BayerPixel(coverage, PaletteBayer4, x, y) == 42;
        }
    if (total2 != 8 || total4 != 8 ||
        BayerPixel(coverage, PaletteBayer2, 0, 0) != 42 ||
        BayerPixel(coverage, PaletteBayer4, 1, 0) != 7)
        return 1;

    PaletteRgb palette[256];
    for (unsigned i = 0; i < 256; ++i)
    {
        const PaletteByte level = 51 * (i % 6);
        palette[i].red = palette[i].green = palette[i].blue = level;
    }

    static PalettePattern expandedPatterns[4096], compactPatterns[4096];
    static PaletteByte tiles[4096 * 16], valid[4096];
    PaletteRenderer expanded(palette, 0, 4, expandedPatterns, tiles, valid);
    PaletteRenderer compact(palette, 0, 4, compactPatterns);
    CinepakDecoder decoder;
    const unsigned rgbStride = 29;
    CinepakByte rgb[rgbStride * 4], output[160], reference[160], saved[160];
    if (decoder.Reset(rgb, sizeof(rgb), 8, 4, rgbStride, &expanded) != CinepakOk)
        return 2;

    bool haveFrame = false;
    for (unsigned scale = 1; scale <= 2; ++scale)
        for (unsigned mode = PaletteBayer2; mode <= PaletteBayer4; ++mode)
        {
            const unsigned width = scale * 8, height = scale * 4, stride = width + 3;
            const PaletteMode paletteMode = static_cast<PaletteMode>(mode);
            std::memset(output, 0xa5, sizeof(output));
            std::memset(reference, 0xa5, sizeof(reference));
            expanded.Bind(output + 1, width, height, stride, scale, paletteMode);
            compact.Bind(reference + 1, width, height, stride, 0, paletteMode);

            if (haveFrame)
            {
                expanded.Render(rgb, 8, 4, rgbStride);
                compact.Render(rgb, 8, 4, rgbStride);
                if (decoder.Decode(unchanged, sizeof(unchanged)) != CinepakOk ||
                    std::memcmp(reference, output, sizeof(output)))
                    return 7;
            }
            if (decoder.Decode(picture, sizeof(picture)) != CinepakOk)
                return 3;
            haveFrame = true;
            compact.Render(rgb, 8, 4, rgbStride);
            if (std::memcmp(reference, output, sizeof(output)))
                return 4;
            std::memcpy(saved, output, sizeof(output));
            if (decoder.Decode(unchanged, sizeof(unchanged)) != CinepakOk ||
                std::memcmp(saved, output, sizeof(output)))
                return 5;

            // Change the palette in place, rebuild the retained frame and
            // verify reuse of old codebook keys without decoding a new key frame.
            palette[2].red ^= 63;
            expanded.InvalidatePalette();
            compact.InvalidatePalette();
            expanded.Render(rgb, 8, 4, rgbStride);
            compact.Render(rgb, 8, 4, rgbStride);
            if (std::memcmp(reference, output, sizeof(output)) ||
                decoder.Decode(unchanged, sizeof(unchanged)) != CinepakOk ||
                std::memcmp(reference, output, sizeof(output)))
                return 6;
        }
    PaletteByte nearest[4096], nearestFrame[32];
    for (unsigned i = 0; i < sizeof(nearest); ++i)
        nearest[i] = static_cast<PaletteByte>(i ^ (i >> 4));
    PaletteRenderer nearestRenderer(palette, nearest, 4, expandedPatterns, tiles, valid);
    nearestRenderer.Bind(output, 16, 8, 16, 2, PaletteNearest);
    nearestRenderer.InvalidatePalette();
    if (decoder.Reset(rgb, sizeof(rgb), 8, 4, rgbStride, &nearestRenderer) != CinepakOk ||
        decoder.Decode(picture, sizeof(picture)) != CinepakOk ||
        decoder.ResetIndexed(nearestFrame, sizeof(nearestFrame), 8, 4, 8, nearest,
                             sizeof(nearest)) != CinepakOk ||
        decoder.Decode(picture, sizeof(picture)) != CinepakOk)
        return 8;
    for (unsigned y = 0; y < 8; ++y)
        for (unsigned x = 0; x < 16; ++x)
            if (output[16 * y + x] != nearestFrame[8 * (y / 2) + x / 2])
                return 9;
    return 0;
}
