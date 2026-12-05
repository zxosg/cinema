#include "pcm_alaw.h"

namespace cinema
{
namespace
{
unsigned char AlawSample(int sample)
{
    const bool positive = sample >= 0;
    const unsigned int magnitude = positive ? sample : -(sample + 1);
    unsigned int segment = 0;
    for (unsigned int top = 255; magnitude > top; top = (top << 1) | 1)
        ++segment;
    const unsigned int shift = segment < 2 ? 4 : segment + 3;
    const unsigned int code = (segment << 4) | ((magnitude >> shift) & 15);
    return static_cast<unsigned char>(code ^ (positive ? 0xd5 : 0x55));
}
}

bool EncodeAlaw(PcmFormat format, const unsigned char* input, unsigned int bytes,
                unsigned char* output, unsigned int capacity, unsigned int& samples, unsigned int volume)
{
    samples = 0;
    if ((format != PcmUnsigned8 && format != PcmSigned16LE) || !input || !output || volume > 100)
        return false;
    const bool wide = format == PcmSigned16LE;
    if (wide && (bytes & 1))
        return false;
    const unsigned int count = wide ? bytes / 2 : bytes;
    if (count > capacity)
        return false;

    const int gain = volume;
    if (wide)
    {
        for (unsigned int i = 0; i < count; ++i)
        {
            const int sample = input[2 * i] + (static_cast<int>(input[2 * i + 1]) << 8);
            const int linear = sample < 32768 ? sample : sample - 65536;
            output[i] = AlawSample(gain == 100 ? linear : linear * gain / 100);
        }
    }
    else
    {
        for (unsigned int i = 0; i < count; ++i)
        {
            const int linear = (static_cast<int>(input[i]) - 128) * 256;
            output[i] = AlawSample(gain == 100 ? linear : linear * gain / 100);
        }
    }
    samples = count;
    return true;
}
}
