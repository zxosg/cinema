#ifndef CINEMA_CINEPAK_H
#define CINEMA_CINEPAK_H

#include "video_decoder.h"

namespace cinema
{
typedef VideoByte CinepakByte;
typedef VideoResult CinepakResult;
typedef VideoDamage CinepakDamage;
const CinepakResult CinepakOk = VideoOk;
const CinepakResult CinepakInvalid = VideoInvalid;
const CinepakResult CinepakUnsupported = VideoUnsupported;
class PaletteRenderer;

class CinepakDecoder : public VideoDecoder
{
public:
    CinepakDecoder();

    // Bind caller-owned RGB24 storage for the sequence. Keep its contents
    // intact between packets: skipped blocks retain the preceding pixels.
    CinepakResult Reset(CinepakByte* pixels, unsigned long bytes,
                        unsigned int width, unsigned int height, unsigned long stride,
                        PaletteRenderer* renderer = 0);

    enum { PaletteEntries = 4096 };
    // Indexed output uses a caller-owned RGB444-to-index table. Keep the table
    // valid and unchanged for the whole sequence.
    CinepakResult ResetIndexed(CinepakByte* pixels, unsigned long bytes,
                               unsigned int width, unsigned int height, unsigned long stride,
                               const CinepakByte* palette, unsigned int entries);

    // Data must not overlap the bound output. On error the output is unusable
    // and Reset plus a new independently decodable frame are required.
    CinepakResult Decode(const CinepakByte* data, unsigned long size);
    const CinepakDamage& Damage() const { return damage_; }
    void ClearDamage();

private:
    // Four shared palette-tile keys, prepared when the RGB book changes.
    struct Vector { CinepakByte pixels[12]; unsigned short keys[4]; bool defined; };
    struct RgbBooks { Vector v1[256], v4[256]; };
    struct IndexedV1 { CinepakByte rows[8]; bool defined; };
    struct IndexedV4 { CinepakByte pixels[4]; bool defined; };
    struct IndexedBooks { IndexedV1 v1[256]; IndexedV4 v4[256]; };
    // Only the format bound by Reset or ResetIndexed is active.
    union Books { RgbBooks rgb; IndexedBooks indexed; };
    enum { MaxStrips = 32 };

    CinepakResult Bind(CinepakByte* pixels, unsigned long bytes, unsigned int width,
                       unsigned int height, unsigned long stride, const CinepakByte* palette,
                       PaletteRenderer* renderer);
    bool LoadBook(Books& books, unsigned int kind,
                         const CinepakByte* data, unsigned long size);
    template<bool Indexed>
    bool DrawStrip(const Books& books, unsigned int mode, const CinepakByte* data,
                   unsigned long size, unsigned int top, unsigned int bottom);
    void DrawRgbVector(const Vector& vector, CinepakByte* destination, unsigned int scale);

    Books books_[MaxStrips];
    CinepakDamage damage_;
    CinepakByte* pixels_;
    const CinepakByte* palette_;
    PaletteRenderer* renderer_;
    unsigned int width_, height_;
    unsigned long stride_;
    bool ready_, previousFrame_;
};
}
#endif
