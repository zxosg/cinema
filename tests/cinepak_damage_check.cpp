#include "cinepak.h"

using namespace cinema;

static const CinepakByte key[] = {
    0, 0, 0, 38, 0, 8, 0, 8, 0, 1,
    0x10, 0, 0, 28, 0, 0, 0, 0, 0, 8, 0, 8,
    0x26, 0, 0, 8, 10, 20, 30, 40,
    0x32, 0, 0, 8, 0, 0, 0, 0
};

static const CinepakByte first[] = {
    0, 0, 0, 31, 0, 8, 0, 8, 0, 1,
    0x11, 0, 0, 21, 0, 0, 0, 0, 0, 8, 0, 8,
    0x31, 0, 0, 9, 0x80, 0, 0, 0, 0
};

static const CinepakByte last[] = {
    0, 0, 0, 31, 0, 8, 0, 8, 0, 1,
    0x11, 0, 0, 21, 0, 0, 0, 0, 0, 8, 0, 8,
    0x31, 0, 0, 9, 0x10, 0, 0, 0, 0
};

int main()
{
    CinepakByte palette[CinepakDecoder::PaletteEntries] = {};
    CinepakByte image[64];
    CinepakDecoder decoder;
    if (decoder.ResetIndexed(image, sizeof(image), 8, 8, 8, palette,
                             sizeof(palette)) != CinepakOk ||
        decoder.Decode(key, sizeof(key)) != CinepakOk || !decoder.Damage().full)
        return 1;

    decoder.ClearDamage();
    if (decoder.Damage().full || decoder.Damage().right[0] || decoder.Damage().right[1])
        return 2;

    if (decoder.Decode(first, sizeof(first)) != CinepakOk ||
        decoder.Damage().left[0] != 0 || decoder.Damage().right[0] != 4 ||
        decoder.Damage().right[1])
        return 3;

    // A skipped presentation leaves the first change pending while another
    // packet updates a different band.
    if (decoder.Decode(last, sizeof(last)) != CinepakOk ||
        decoder.Decode(0, 0) != CinepakOk ||
        decoder.Damage().left[0] != 0 || decoder.Damage().right[0] != 4 ||
        decoder.Damage().left[1] != 4 || decoder.Damage().right[1] != 8)
        return 4;

    decoder.ClearDamage();
    if (decoder.Decode(0, 0) != CinepakOk ||
        decoder.Damage().right[0] || decoder.Damage().right[1])
        return 5;
    if (decoder.Decode(key, sizeof(key)) != CinepakOk ||
        decoder.Damage().left[0] || decoder.Damage().left[1] ||
        decoder.Damage().right[0] != 8 || decoder.Damage().right[1] != 8)
        return 6;
    // A format switch must select the other book layout and discard old entries.
    CinepakByte rgb[64 * 3];
    if (decoder.Reset(rgb, sizeof(rgb), 8, 8, 24) != CinepakOk ||
        decoder.Decode(key, sizeof(key)) != CinepakOk ||
        rgb[0] != 10 || rgb[1] != 10 || rgb[2] != 10 || rgb[6] != 20 ||
        rgb[48] != 30 || rgb[54] != 40)
        return 7;

    palette[0] = 4;
    palette[0x111] = 9;
    palette[0x222] = 12;
    if (decoder.ResetIndexed(image, sizeof(image), 8, 8, 8, palette,
                             sizeof(palette)) != CinepakOk ||
        decoder.Decode(first, sizeof(first)) != CinepakInvalid ||
        decoder.ResetIndexed(image, sizeof(image), 8, 8, 8, palette,
                             sizeof(palette)) != CinepakOk ||
        decoder.Decode(key, sizeof(key)) != CinepakOk ||
        image[0] != 4 || image[2] != 9 || image[16] != 9 || image[18] != 12)
        return 8;
    return 0;
}
