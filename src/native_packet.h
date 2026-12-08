#ifndef CINEMA_NATIVE_PACKET_H
#define CINEMA_NATIVE_PACKET_H

#include "video_decoder.h"

namespace cinema
{
// PNT4 uses independent LZ4 blocks around PNT3 tile packets.
inline bool NativePacketLength(const VideoByte*& input, const VideoByte* end,
                               unsigned long& count, unsigned long limit)
{
    unsigned int more;
    do
    {
        if (input == end)
            return false;
        more = *input++;
        if (more > limit - count)
            return false;
        count += more;
    }
    while (more == 255);
    return true;
}

inline bool DecodeNativePacket(const VideoByte* input, unsigned long bytes,
                               VideoByte* output, unsigned long capacity)
{
    const VideoByte* const end = input + bytes;
    unsigned long written = 0;
    while (input != end)
    {
        const unsigned int token = *input++;
        unsigned long literals = token >> 4;
        const unsigned long left = capacity - written;
        if (literals > left ||
            (literals == 15 && !NativePacketLength(input, end, literals, left)) ||
            literals > static_cast<unsigned long>(end - input))
            return false;
        while (literals--)
            output[written++] = *input++;
        if (input == end)
            return written == capacity && !(token & 15);
        if (end - input < 2)
            return false;
        const unsigned int offset = input[0] | (input[1] << 8);
        input += 2;
        unsigned long length = 4 + (token & 15);
        const unsigned long remaining = capacity - written;
        if (!offset || offset > written || length > remaining ||
            ((token & 15) == 15 && !NativePacketLength(input, end, length, remaining)))
            return false;
        unsigned long source = written - offset;
        while (length--)
            output[written++] = output[source++];
    }
    return false;
}

inline bool UnpackNativePacket(const VideoByte*& input, unsigned long& bytes,
                               VideoByte* output, unsigned long capacity)
{
    if (!input || bytes < 5 || input[0] > 1)
        return false;
    const unsigned long length = input[1] | (input[2] << 8) | (input[3] << 16);
    if (!length)
    {
        if (bytes - 4 > capacity || input[0] != input[4])
            return false;
        input += 4;
        bytes -= 4;
        return true;
    }
    else
    {
        if (!output || length >= capacity ||
            !DecodeNativePacket(input + 4, bytes - 4, output + 1, length))
            return false;
        output[0] = input[0];
        bytes = length + 1;
    }
    input = output;
    return true;
}
}

#endif
