#include "cinepak.h"

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <vector>

using namespace cinema;

static unsigned long PacketSize(const CinepakByte* length)
{
    unsigned long size = 0;
    for (unsigned int i = 0; i < 4; ++i)
        size = (size << 8) | length[i];
    return size;
}

int main(int argc, char** argv)
{
    if (argc != 4 && (argc != 5 || std::strcmp(argv[4], "indexed")))
        return 64;
    const bool indexed = argc == 5;
    const unsigned int width = std::atoi(argv[1]);
    const unsigned int height = std::atoi(argv[2]);
    const unsigned long rowBytes = (indexed ? 1UL : 3UL) * width;
    const unsigned long stride = rowBytes + 5;
    const CinepakByte guard = 0xa5;
    std::vector<CinepakByte> output(stride * height + 2, guard);
    CinepakDecoder decoder;
    CinepakByte palette[CinepakDecoder::PaletteEntries];
    for (unsigned int i = 0; i < sizeof(palette); ++i)
        palette[i] = static_cast<CinepakByte>(i ^ (i >> 4) ^ (i >> 8));
    CinepakResult result = indexed ?
        decoder.ResetIndexed(&output[1], stride * height, width, height, stride,
                             palette, sizeof(palette)) :
        decoder.Reset(&output[1], stride * height, width, height, stride);
    if (result != CinepakOk)
        return result;

    std::ifstream input(argv[3], std::ios::binary);
    CinepakByte length[4];
    while (input.read(reinterpret_cast<char*>(length), sizeof(length)))
    {
        const unsigned long size = PacketSize(length);
        if (size > 0xffffffUL)
            return 65;
        std::vector<CinepakByte> packet(size);
        if (size && !input.read(reinterpret_cast<char*>(&packet[0]), size))
            return 65;
        result = decoder.Decode(size ? &packet[0] : 0, size);
        if (output.front() != guard || output.back() != guard)
            return 66;
        for (unsigned int y = 0; y < height; ++y)
        {
            const unsigned long row = 1 + y * stride;
            for (unsigned long x = rowBytes; x < stride; ++x)
                if (output[row + x] != guard)
                    return 66;
        }
        if (result != CinepakOk)
        {
            if (decoder.Decode(0, 0) != CinepakInvalid)
                return 67;
            return result;
        }
        for (unsigned int y = 0; y < height; ++y)
            std::cout.write(reinterpret_cast<const char*>(&output[1 + stride * y]), rowBytes);
    }
    return input.eof() && input.gcount() == 0 ? 0 : 65;
}
