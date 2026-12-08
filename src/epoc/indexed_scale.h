#ifndef CINEMA_INDEXED_SCALE_H
#define CINEMA_INDEXED_SCALE_H

namespace cinema
{
// The R5 indexed display uses one byte per pixel. Source and destination
// rows are disjoint, and the caller supplies the complete row spans.
inline void MakeNearestMap(unsigned int source, unsigned int target, unsigned short* map)
{
    for (unsigned int i = 0; i < target; ++i)
        map[i] = static_cast<unsigned long>(i) * source / target;
}

inline void HalfIndexedRow(const unsigned char* source, unsigned char* target, unsigned int width)
{
    for (unsigned int x = 0; x < width; ++x)
        target[x] = source[2 * x];
}

inline void DoubleIndexedRow(const unsigned char* source, unsigned short* target,
                             unsigned int sourceWidth, const unsigned short* pairs)
{
    for (unsigned int x = 0; x < sourceWidth; ++x)
        target[x] = pairs[source[x]];
}

inline bool MatchesDoubledPixel(const unsigned char* screen, unsigned int stride,
                                unsigned short top, unsigned short bottom)
{
    return screen[0] == (top & 255) && screen[1] == (top >> 8) &&
           screen[stride] == (bottom & 255) && screen[stride + 1] == (bottom >> 8);
}

inline void MapIndexedRow(const unsigned char* source, unsigned char* target,
                          unsigned int width, const unsigned short* columns)
{
    for (unsigned int x = 0; x < width; ++x)
        target[x] = source[columns[x]];
}
}

#endif
