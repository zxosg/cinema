#ifndef CINEMA_CINEPAK_H
#define CINEMA_CINEPAK_H

namespace cinema
{
typedef unsigned char CinepakByte;

enum CinepakResult { CinepakOk, CinepakInvalid, CinepakUnsupported };

// Accumulated changes since the caller last presented the indexed surface.
struct CinepakDamage
{
    enum { MaxBands = 60 };
    bool full;
    unsigned short left[MaxBands], right[MaxBands];
};

class CinepakDecoder
{
public:
    CinepakDecoder();

    // Bind caller-owned RGB24 storage for the sequence. Keep its contents
    // intact between packets: skipped blocks retain the preceding pixels.
    CinepakResult Reset(CinepakByte* pixels, unsigned long bytes,
                        unsigned int width, unsigned int height, unsigned long stride);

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
    struct Vector { CinepakByte pixels[12]; bool defined; };
    struct Books { Vector v1[256], v4[256]; };
    enum { MaxStrips = 32 };

    CinepakResult Bind(CinepakByte* pixels, unsigned long bytes, unsigned int width,
                       unsigned int height, unsigned long stride, const CinepakByte* palette);
    bool LoadBook(Vector* book, unsigned int kind,
                         const CinepakByte* data, unsigned long size);
    bool DrawStrip(const Books& books, unsigned int mode, const CinepakByte* data,
                   unsigned long size, unsigned int top, unsigned int bottom);
    void DrawVector(const Vector& vector, CinepakByte* destination, unsigned int scale);

    void MarkBand(unsigned int y, unsigned int left, unsigned int right);

    Books books_[MaxStrips];
    CinepakDamage damage_;
    CinepakByte* pixels_;
    const CinepakByte* palette_;
    unsigned int width_, height_, pixelBytes_;
    unsigned long stride_;
    bool ready_, previousFrame_;
};
}
#endif
