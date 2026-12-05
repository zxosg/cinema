#ifndef CINEMA_PCM_ALAW_H
#define CINEMA_PCM_ALAW_H

namespace cinema
{
enum PcmFormat { PcmUnsigned8, PcmSigned16LE };

// Conversion is all-or-nothing for invalid input. Source and destination
// must not overlap. On success, samples contains the number of bytes written.
bool EncodeAlaw(PcmFormat format, const unsigned char* input, unsigned int bytes,
                unsigned char* output, unsigned int capacity, unsigned int& samples, unsigned int volume = 100);
}
#endif
