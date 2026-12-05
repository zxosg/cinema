#include "pcm_alaw.h"

#include <iostream>
#include <vector>

using namespace cinema;

int main()
{
    const unsigned char pcm[] = { 0, 0, 255, 127, 0, 128, 255, 255 };
    unsigned char result[4] = { 17, 17, 17, 17 };
    unsigned int samples = 99;
    if (EncodeAlaw(PcmSigned16LE, pcm, 3, result, 4, samples) || samples ||
        EncodeAlaw(PcmSigned16LE, pcm, 8, result, 3, samples) || samples ||
        EncodeAlaw(PcmUnsigned8, 0, 1, result, 4, samples) || samples ||
        EncodeAlaw(PcmUnsigned8, pcm, 1, 0, 4, samples) || samples)
        return 1;
    for (unsigned int i = 0; i < sizeof(result); ++i)
        if (result[i] != 17)
            return 2;
    if (!EncodeAlaw(PcmSigned16LE, pcm, sizeof(pcm), result, 4, samples) ||
        samples != 4 || result[0] != 0xd5 || result[1] != 0xaa ||
        result[2] != 0x2a || result[3] != 0x55)
        return 3;

    if (!EncodeAlaw(PcmSigned16LE, pcm, sizeof(pcm), result, 4, samples, 0) ||
        result[0] != 0xd5 || result[1] != 0xd5 ||
        result[2] != 0xd5 || result[3] != 0xd5)
        return 7;
    const unsigned char mid[] = { 0, 1, 0, 255 };
    unsigned char attenuated[2];
    const unsigned char half[] = { 128, 0, 128, 255 };
    if (!EncodeAlaw(PcmSigned16LE, mid, sizeof(mid), attenuated, 2, samples, 50) ||
        !EncodeAlaw(PcmSigned16LE, half, sizeof(half), result, 4, samples) ||
        attenuated[0] != result[0] || attenuated[1] != result[1] ||
        EncodeAlaw(PcmSigned16LE, mid, sizeof(mid), attenuated, 2, samples, 101))
        return 8;

    std::vector<unsigned char> in16(131072), out16(65536);
    std::vector<unsigned char> in8(256), out8(256);
    for (unsigned int i = 0; i < out16.size(); ++i)
    {
        in16[2 * i] = i & 255;
        in16[2 * i + 1] = i >> 8;
    }
    for (unsigned int i = 0; i < in8.size(); ++i)
        in8[i] = i;

    if (!EncodeAlaw(PcmSigned16LE, &in16[0], in16.size(), &out16[0], out16.size(), samples) ||
        samples != out16.size())
        return 4;
    if (!EncodeAlaw(PcmUnsigned8, &in8[0], in8.size(), &out8[0], out8.size(), samples) ||
        samples != out8.size())
        return 5;
    std::cout.write(reinterpret_cast<const char*>(&out16[0]), out16.size());
    std::cout.write(reinterpret_cast<const char*>(&out8[0]), out8.size());
    return std::cout ? 0 : 6;
}
