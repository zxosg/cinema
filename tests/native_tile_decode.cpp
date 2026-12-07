#include "avi.h"
#include "native_tile.h"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>

using namespace cinema;

class Input : public AviSource
{
public:
    Input(std::istream& stream)
        : data_((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>()) {}

    AviOffset Size() const { return data_.size(); }

    bool Read(AviOffset offset, AviByte* bytes, unsigned int count)
    {
        if (offset > data_.size() || count > data_.size() - offset)
            return false;
        std::copy(data_.begin() + offset, data_.begin() + offset + count, bytes);
        return true;
    }

private:
    std::vector<AviByte> data_;
};

int main(int argc, char** argv)
{
    if (argc != 2)
        return 64;
    std::ifstream file(argv[1], std::ios::binary);
    Input input(file);
    AviReader reader;
    if (reader.Open(input) != AviOk || reader.Format().codec != AviNativeTile)
        return 1;
    const AviFormat& format = reader.Format();
    if (format.width != 320 || format.height != 240)
        return 2;

    std::vector<VideoByte> pixels(320 * 240);
    std::vector<VideoByte> displayed(pixels.size());
    NativeTileDecoder decoder;
    if (decoder.Reset(&pixels[0], format.width, format.height) != VideoOk)
        return 3;
    AviPacket packet;
    AviResult result;
    unsigned int frame = 0;
    while ((result = reader.Next(packet)) == AviOk)
    {
        if (packet.kind != AviVideo)
            continue;
        std::vector<VideoByte> data(packet.size ? packet.size : 1);
        if (!input.Read(packet.offset, &data[0], packet.size))
            return 4;
        if (data[0] == 1 && decoder.Reset(&pixels[0], format.width, format.height) != VideoOk)
            return 5;
        if (decoder.Decode(&data[0], packet.size) != VideoOk)
            return 6;
        std::cout.write(reinterpret_cast<const char*>(&pixels[0]), pixels.size());
        // Simulate dropping two presentations between updates. Applying the
        // accumulated spans must reconstruct the latest indexed surface.
        if (frame++ % 3 == 0)
        {
            const VideoDamage& damage = decoder.Damage();
            if (damage.full)
                displayed = pixels;
            else
                for (unsigned int band = 0; band < VideoDamage::MaxBands; ++band)
                {
                    if (!damage.right[band])
                        continue;
                    for (unsigned int row = 4 * band; row < 4 * band + 4; ++row)
                    {
                        const unsigned int start = row * format.width + damage.left[band];
                        const unsigned int end = row * format.width + damage.right[band];
                        std::copy(pixels.begin() + start, pixels.begin() + end,
                                  displayed.begin() + start);
                    }
                }
            if (displayed != pixels)
                return 8;
            decoder.ClearDamage();
        }
    }
    return result == AviEnd && std::cout ? 0 : 7;
}
