#include "indexed_scale.h"

using namespace cinema;

int main()
{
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
