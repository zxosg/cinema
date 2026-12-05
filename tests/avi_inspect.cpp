#include "avi.h"

#include <climits>
#include <cstdlib>
#include <fstream>
#include <iostream>

using namespace cinema;

class InputFile : public AviSource
{
public:
    InputFile(const char* path, AviOffset failAt)
        : file_(path, std::ios::binary), size_(0), failAt_(failAt)
    {
        file_.seekg(0, std::ios::end);
        if (file_.tellg() >= 0)
            size_ = static_cast<AviOffset>(file_.tellg());
    }

    AviOffset Size() const { return size_; }

    bool Read(AviOffset offset, AviByte* data, unsigned int count)
    {
        if (offset > size_ || count > size_ - offset)
            std::abort();
        if (failAt_ >= offset && failAt_ - offset < count)
            return false;
        file_.seekg(offset);
        return !!file_.read(reinterpret_cast<char*>(data), count);
    }

private:
    std::ifstream file_;
    AviOffset size_;
    AviOffset failAt_;
};

int main(int argc, char** argv)
{
    if (argc != 2 && argc != 3)
        return 64;
    InputFile source(argv[1], argc == 3 ? std::strtoul(argv[2], 0, 10) : ULONG_MAX);
    AviReader reader;
    AviResult result = reader.Open(source);
    if (result != AviOk)
        return result;
    const AviFormat& format = reader.Format();
    std::cout << format.width << ' ' << format.height << ' '
              << format.videoRate << ' ' << format.videoScale << ' '
              << format.audioRate << ' ' << format.audioBits << ' '
              << format.audioBlockAlign << ' ' << format.videoLength << '\n';
    AviPacket packet;
    while ((result = reader.Next(packet)) == AviOk)
        std::cout << (packet.kind == AviVideo ? 'v' : 'a') << ' '
                  << packet.offset << ' ' << packet.size << '\n';
    if (reader.Next(packet) != result)
        return 65;
    return result == AviEnd ? 0 : result;
}
