#include "smc_probe.h"

using namespace cinema;

int main()
{
    const unsigned int width = 8, height = 4;
    VideoByte rgb[width * height * 3];
    VideoByte indices[width * height];
    PaletteRgb palette[256] = {};
    palette[3].red = 210;
    palette[7].blue = 240;

    SmcProbeDecoder decoder;
    decoder.Reset(rgb, indices, width, height, 0, palette);
    // Define pair zero, use both colours, then repeat the block.
    const VideoByte first[] = { 0, 0, 0, 10, 0x80, 3, 7, 0xaa, 0xaa, 0x20 };
    if (decoder.Decode(first, sizeof(first)) != VideoOk)
        return 1;
    for (unsigned int pixel = 0; pixel < width * height; ++pixel)
        if (indices[pixel] != (pixel % 2 ? 3 : 7))
            return 2;

    decoder.ClearDamage();
    // Keep block zero, then reference pair zero from the previous frame.
    const VideoByte second[] = { 0, 0, 0, 9, 0x00, 0x90, 0, 0, 0 };
    if (decoder.Decode(second, sizeof(second)) != VideoOk)
        return 3;
    for (unsigned int pixel = 0; pixel < width * height; ++pixel)
    {
        const bool red = pixel % width >= 4 || pixel % 2;
        if (rgb[3 * pixel] != (red ? 210 : 0) || rgb[3 * pixel + 2] != (red ? 0 : 240))
            return 4;
    }
    const VideoDamage& damage = decoder.Damage();
    if (damage.full || damage.left[0] != 4 || damage.right[0] != 8)
        return 5;

    const VideoByte truncated[] = { 0, 0, 0, 6, 0x80, 3 };
    return decoder.Decode(truncated, sizeof(truncated)) == VideoInvalid ? 0 : 6;
}
