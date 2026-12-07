#include "palette_render.h"

namespace cinema
{
#if defined(__MARM__) && defined(__GNUC__) && !defined(CINEMA_PORTABLE_PALETTE)
#define CINEMA_PACKED_PALETTE

// EPOC MARM is little-endian. The caller checks word alignment for
// destinations and LDMIA sources, and halfword alignment for paired sources.
static inline void WriteTile4(PaletteByte* destination, const PaletteByte* source,
                              unsigned long stride)
{
    asm volatile(
        "ldmia %1, {r0-r3}\n\t"
        "str r0, [%0]\n\t"
        "add ip, %0, %2\n\t"
        "str r1, [ip]\n\t"
        "add ip, ip, %2\n\t"
        "str r2, [ip]\n\t"
        "str r3, [ip, %2]"
        : : "r"(destination), "r"(source), "r"(stride)
        : "r0", "r1", "r2", "r3", "ip", "memory");
}

static inline void WriteTilePair2(PaletteByte* destination, const PaletteByte* left,
                                 const PaletteByte* right, unsigned long stride)
{
    asm volatile(
        "ldrh r0, [%1]\n\t"
        "ldrh r1, [%2]\n\t"
        "orr r0, r0, r1, lsl #16\n\t"
        "str r0, [%0]\n\t"
        "ldrh r0, [%1, #4]\n\t"
        "ldrh r1, [%2, #4]\n\t"
        "orr r0, r0, r1, lsl #16\n\t"
        "str r0, [%0, %3]"
        : : "r"(destination), "r"(left), "r"(right), "r"(stride)
        : "r0", "r1", "memory");
}
#endif

bool VerifyPaletteWriters()
{
#ifdef CINEMA_PACKED_PALETTE
    const unsigned long source[4] = { 0x7d281a09UL, 0x304fb361UL, 0x9872a403UL, 0xf1edc201UL };
    unsigned long target[12] = { 0 };
    const PaletteByte* input = reinterpret_cast<const PaletteByte*>(source);
    PaletteByte* output = reinterpret_cast<PaletteByte*>(target);
    WriteTile4(output, input, 12);
    for (unsigned int y = 0; y < 4; ++y)
        if (target[3 * y] != source[y] || target[3 * y + 1] || target[3 * y + 2])
            return false;
    WriteTilePair2(output, input + 8, input + 2, 12);
    for (unsigned int y = 0; y < 2; ++y)
    {
        const unsigned int row = 4 * y;
        const PaletteByte* destination = output + 12 * y;
        if (destination[0] != input[row + 8] || destination[1] != input[row + 9] ||
            destination[2] != input[row + 2] || destination[3] != input[row + 3] ||
            target[3 * y + 1] || target[3 * y + 2])
            return false;
    }
#endif
    return true;
}

// Distances use weighted squared component error in the display's RGB
// space. Mixing penalizes high endpoint contrast to limit visible grain.
static inline long PaletteDot(long red, long green, long blue, long r, long g, long b)
{
    return 3 * red * r + 6 * green * g + 2 * blue * b;
}

PalettePattern MatchPalette(const PaletteRgb* palette, int red, int green, int blue)
{
    int first = 0;
    long best = 2147483647L;
    for (int i = 0; i < 256; ++i)
    {
        const long r = red - palette[i].red, g = green - palette[i].green, b = blue - palette[i].blue;
        const long distance = PaletteDot(r, g, b, r, g, b);
        if (distance < best)
        {
            best = distance;
            first = i;
        }
    }
    PalettePattern result = { static_cast<PaletteByte>(first),
                              static_cast<PaletteByte>(first), 0, 1 };
    if (!best)
        return result;

    best *= 256;
    const long r = red - palette[first].red, g = green - palette[first].green,
               b = blue - palette[first].blue;
    for (int i = 0; i < 256; ++i)
    {
        const long dr = palette[i].red - palette[first].red;
        const long dg = palette[i].green - palette[first].green;
        const long db = palette[i].blue - palette[first].blue;
        const long length = PaletteDot(dr, dg, db, dr, dg, db);
        const long projection = PaletteDot(r, g, b, dr, dg, db);
        if (projection <= 0 || !length)
            continue;
        // The chosen first endpoint is closest, so projection cannot
        // exceed half the squared segment length. The quotient is at most 8.
        long numerator = 16 * projection + length / 2;
        long rounded = 0;
        for (long bit = 8; bit; bit >>= 1)
        {
            if (numerator >= bit * length)
            {
                numerator -= bit * length;
                rounded += bit;
            }
        }
        if (!rounded)
            continue;
        const long er = 16 * r - rounded * dr, eg = 16 * g - rounded * dg,
                   eb = 16 * b - rounded * db;
        const long score = PaletteDot(er, eg, eb, er, eg, eb) +
                           length * rounded * (16 - rounded) / 8;
        if (score < best)
        {
            best = score;
            result.second = static_cast<PaletteByte>(i);
            result.coverage = static_cast<PaletteByte>(rounded);
        }
    }
    return result;
}

PaletteByte BayerPixel(const PalettePattern& pattern, PaletteMode mode,
                              unsigned int x, unsigned int y)
{
    static const PaletteByte bayer2[2][2] = { {0, 2}, {3, 1} };
    static const PaletteByte bayer4[4][4] = {
        {0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}
    };
    if (mode == PaletteBayer2)
        return bayer2[y & 1][x & 1] < (pattern.coverage + 2U) / 4 ?
            pattern.second : pattern.first;
    return mode != PaletteNearest && bayer4[y & 3][x & 3] < pattern.coverage ?
        pattern.second : pattern.first;
}

PaletteRenderer::PaletteRenderer(const PaletteRgb* colours, const PaletteByte* nearest,
                                 unsigned int bits, PalettePattern* patterns,
                                 PaletteByte* tiles, PaletteByte* tileValid)
    : colours_(colours), nearest_(nearest), bits_(bits), patterns_(patterns),
      tiles_(tiles), tileValid_(tileValid), pixels_(0), width_(0), height_(0),
      stride_(0), scale_(0), mode_(PaletteNearest)
{
}

void PaletteRenderer::InvalidatePalette()
{
    for (unsigned int i = 0; i < (1U << (3 * bits_)); ++i)
        patterns_[i].valid = 0;
    InvalidateTiles();
}

void PaletteRenderer::PrimeMatches(const PaletteByte* matches)
{
    for (unsigned int i = 0; i < (1U << (3 * bits_)); ++i, matches += 3)
    {
        PalettePattern& entry = patterns_[i];
        entry.first = matches[0];
        entry.second = matches[1];
        entry.coverage = matches[2];
        entry.valid = 1;
    }
    InvalidateTiles();
}

void PaletteRenderer::Bind(PaletteByte* pixels, unsigned int width, unsigned int height, unsigned long stride,
                           unsigned int scale, PaletteMode mode)
{
    if (mode != mode_)
        InvalidateTiles();
    pixels_ = pixels;
    width_ = width;
    height_ = height;
    stride_ = stride;
    scale_ = mode == PaletteBilinear4 ? 0 : scale;
    mode_ = mode;
}

unsigned short PaletteRenderer::Prepare(const PaletteByte* rgb)
{
    const unsigned int shift = 8 - bits_;
    const unsigned short key = ((rgb[0] >> shift) << (2 * bits_)) |
                               ((rgb[1] >> shift) << bits_) | (rgb[2] >> shift);
    if (tiles_)
        Tile(key);
    else
        Pattern(key);
    return key;
}

void PaletteRenderer::DrawVector(const unsigned short* keys, unsigned int x, unsigned int y,
                                 unsigned int sourceSide)
{
    if (!scale_)
        return;
    const unsigned int side = sourceSide * scale_;
    x *= scale_;
    y *= scale_;
#ifdef CINEMA_PACKED_PALETTE
    if (side == 2 && tiles_ && !((reinterpret_cast<unsigned long>(pixels_) | stride_ | x | y) & 3) &&
        !(reinterpret_cast<unsigned long>(tiles_) & 1))
    {
        PaletteByte* output = pixels_ + y * stride_ + x;
        WriteTilePair2(output, Tile(keys[0]), Tile(keys[1]) + 2, stride_);
        WriteTilePair2(output + 2 * stride_, Tile(keys[2]) + 8, Tile(keys[3]) + 10, stride_);
        return;
    }
#endif
    DrawTile(keys[0], x, y, side);
    DrawTile(keys[1], x + side, y, side);
    DrawTile(keys[2], x, y + side, side);
    DrawTile(keys[3], x + side, y + side, side);
}

void PaletteRenderer::Render(const PaletteByte* rgb, unsigned int sourceWidth, unsigned int sourceHeight,
                             unsigned long sourceStride)
{
    if (scale_ == 2)
    {
        for (unsigned int y = 0; y < sourceHeight; ++y)
            for (unsigned int x = 0; x < sourceWidth; ++x)
                DrawTile(Prepare(rgb + y * sourceStride + 3UL * x), 2 * x, 2 * y, 2);
        return;
    }
    for (unsigned int y = 0; y < height_; ++y)
    {
        const unsigned long sy = static_cast<unsigned long>(y) * sourceHeight;
        PaletteByte* output = pixels_ + y * stride_;
        for (unsigned int x = 0; x < width_; ++x)
        {
            const unsigned long sx = static_cast<unsigned long>(x) * sourceWidth;
            const PaletteByte* sample = rgb + (sy / height_) * sourceStride + 3 * (sx / width_);
            PaletteByte colour[3];
            if (mode_ == PaletteBilinear4)
            {
                const unsigned int x1 = sx / width_ + 1 < sourceWidth ? 3 : 0;
                const unsigned long y1 = sy / height_ + 1 < sourceHeight ? sourceStride : 0;
                const unsigned long fx = (sx % width_) * 256 / width_;
                const unsigned long fy = (sy % height_) * 256 / height_;
                for (unsigned int c = 0; c < 3; ++c)
                {
                    const unsigned long top = sample[c] * (256 - fx) + sample[x1 + c] * fx;
                    const unsigned long bottom = sample[y1 + c] * (256 - fx) + sample[y1 + x1 + c] * fx;
                    colour[c] = (top * (256 - fy) + bottom * fy + 32768) >> 16;
                }
                sample = colour;
            }
            const unsigned short key = Prepare(sample);
            output[x] = tiles_ ? tiles_[16UL * key + 4 * (y & 3) + (x & 3)] :
                BayerPixel(Pattern(key), mode_, x, y);
        }
    }
}

void PaletteRenderer::InvalidateTiles()
{
    if (tiles_)
        for (unsigned int i = 0; i < (1U << (3 * bits_)); ++i)
            tileValid_[i] = 0;
}

PalettePattern PaletteRenderer::Pattern(unsigned int key)
{
    if (mode_ == PaletteNearest && nearest_ && bits_ == 4)
    {
        const PaletteByte index = nearest_[key];
        const PalettePattern nearest = { index, index, 0, 1 };
        return nearest;
    }
    PalettePattern& entry = patterns_[key];
    if (!entry.valid)
    {
        const unsigned int mask = (1U << bits_) - 1;
        const unsigned int step = 1U << (8 - bits_);
        entry = MatchPalette(colours_, ((key >> (2 * bits_)) & mask) * step + step / 2,
                             ((key >> bits_) & mask) * step + step / 2,
                             (key & mask) * step + step / 2);
    }
    return entry;
}

const PaletteByte* PaletteRenderer::Tile(unsigned int key)
{
    PaletteByte* tile = tiles_ + 16UL * key;
    // A book loaded under a previous mode retains its keys. Rebuild only
    // the tiles that are reused after a mode change.
    if (!tileValid_[key])
    {
        const PalettePattern pattern = Pattern(key);
        for (unsigned int dy = 0; dy < 4; ++dy)
            for (unsigned int dx = 0; dx < 4; ++dx)
                tile[4 * dy + dx] = BayerPixel(pattern, mode_, dx, dy);
        tileValid_[key] = 1;
    }
    return tile;
}

void PaletteRenderer::DrawTile(unsigned int key, unsigned int x, unsigned int y, unsigned int side)
{
    PaletteByte* output = pixels_ + y * stride_ + x;
    if (tiles_)
    {
        const PaletteByte* tile = Tile(key) + 4 * (y & 3) + (x & 3);
#ifdef CINEMA_PACKED_PALETTE
        if (side == 4 && !((reinterpret_cast<unsigned long>(output) |
                           reinterpret_cast<unsigned long>(tile) | stride_) & 3))
        {
            WriteTile4(output, tile, stride_);
            return;
        }
#endif
        // Decoder rectangles are aligned to their power-of-two side.
        for (unsigned int dy = 0; dy < side; ++dy)
        {
            PaletteByte* row = output + dy * stride_;
            const PaletteByte* source = tile + 4 * dy;
            row[0] = source[0];
            if (side >= 2)
                row[1] = source[1];
            if (side == 4)
            {
                row[2] = source[2];
                row[3] = source[3];
            }
        }
    }
    else
    {
        const PalettePattern pattern = Pattern(key);
        for (unsigned int dy = 0; dy < side; ++dy)
            for (unsigned int dx = 0; dx < side; ++dx)
                output[dy * stride_ + dx] = BayerPixel(pattern, mode_, x + dx, y + dy);
    }
}
}
