#include "avi.h"
#include "msvideo1.h"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>

using namespace cinema;

class Input : public AviSource
{
public:
    Input(std::istream& stream, bool headerOnly)
        : data((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>()),
          headerOnly_(headerOnly) {}

    AviOffset Size() const { return data.size(); }

    bool Read(AviOffset offset, AviByte* bytes, unsigned int count)
    {
        if ((headerOnly_ && count > 64) || offset > data.size() || count > data.size() - offset)
            return false;
        std::copy(data.begin() + offset, data.begin() + offset + count, bytes);
        return true;
    }

private:
    std::vector<AviByte> data;
    bool headerOnly_;
};

int main(int argc, char** argv)
{
    if (argc != 2 && argc != 3)
        return 64;
    const bool headerOnly = argc == 3;
    std::ifstream file(argv[1], std::ios::binary);
    Input source(file, headerOnly);
    AviReader reader;
    if (reader.Open(source) != AviOk || reader.Format().codec != AviMsVideo1)
        return 1;
    if (headerOnly)
        return 0;
    const AviFormat& format = reader.Format();
    const unsigned int width = format.width, height = format.height;
    const unsigned long stride = 3UL * width + 5;
    std::vector<VideoByte> rgb(stride * height + 1, 0xa5), indices(width * height);
    std::vector<PaletteByte> pixels(4UL * width * height), expected(pixels.size());
    PaletteRgb native[256];
    PaletteByte nearest[4096];
    PalettePattern matches[4096] = {};
    for (unsigned int i = 0; i < 256; ++i)
        native[i].red = native[i].green = native[i].blue = i;
    for (unsigned int i = 0; i < 4096; ++i)
        nearest[i] = i ^ (i >> 4) ^ (i >> 8);
    PaletteRenderer direct(native, nearest, 4, matches);
    PaletteRenderer reference(native, nearest, 4, matches);
    direct.Bind(&pixels[0], width * 2, height * 2, width * 2, 2, PaletteNearest);
    reference.Bind(&expected[0], width * 2, height * 2, width * 2, 0, PaletteNearest);
    PaletteRgb sourcePalette[256];
    if (format.videoBits == 8 && reader.ReadVideoPalette(sourcePalette) != AviOk)
        return 2;
    MsVideo1Decoder decoder;
    if (decoder.Reset(&rgb[1], rgb.size() - 1, width, height, stride, format.videoBits,
                      &direct, &indices[0], indices.size(), format.videoBits == 8 ? sourcePalette : 0) != VideoOk)
        return 2;

    AviPacket packet;
    AviResult result;
    while ((result = reader.Next(packet)) == AviOk)
    {
        if (packet.kind == AviAudio)
            continue;
        std::vector<VideoByte> bytes(packet.size ? packet.size : 1);
        if (!source.Read(packet.offset, &bytes[0], packet.size))
            return 3;
        if (packet.kind == AviPalette)
        {
            if (decoder.ChangePalette(&bytes[0], packet.size) != VideoOk)
                return 4;
            continue;
        }
        if (decoder.Decode(&bytes[0], packet.size) != VideoOk)
            return 5;
        reference.Render(&rgb[1], width, height, stride);
        if (pixels != expected || rgb[0] != 0xa5)
            return 6;
        for (unsigned int y = 0; y < height; ++y)
        {
            const VideoByte* row = &rgb[1 + stride * y];
            for (unsigned long x = 3UL * width; x < stride; ++x)
                if (row[x] != 0xa5)
                    return 6;
            std::cout.write(reinterpret_cast<const char*>(row), 3UL * width);
        }
        decoder.ClearDamage();
    }
    return result == AviEnd && std::cout ? 0 : 7;
}
