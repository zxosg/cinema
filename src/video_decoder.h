#ifndef CINEMA_VIDEO_DECODER_H
#define CINEMA_VIDEO_DECODER_H

namespace cinema
{
typedef unsigned char VideoByte;

enum VideoResult { VideoOk, VideoInvalid, VideoUnsupported };

struct VideoDamage
{
    enum { MaxBands = 60 };
    bool full;
    unsigned short left[MaxBands], right[MaxBands];

    void Clear(bool track, unsigned int height)
    {
        full = !track || height / 4 > MaxBands;
        for (unsigned int band = 0; band < MaxBands; ++band)
            right[band] = 0;
    }

    void MarkBand(unsigned int y, unsigned int start, unsigned int end)
    {
        const unsigned int band = y / 4;
        if (!right[band] || start < left[band])
            left[band] = start;
        if (end > right[band])
            right[band] = end;
    }
};

// The caller binds codec-specific configuration and owns the output surfaces.
// Damage accumulates until the caller presents the frame and clears it.
class VideoDecoder
{
public:
    virtual ~VideoDecoder() {}
    virtual VideoResult Decode(const VideoByte* data, unsigned long size) = 0;
    virtual const VideoDamage& Damage() const = 0;
    virtual void ClearDamage() = 0;
};
}
#endif
