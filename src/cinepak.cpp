#include "cinepak.h"
#include "palette_render.h"

#ifdef CINEMA_CINEPAK_PROBE
#include "cinepak_probe.h"
#endif

namespace cinema
{
namespace
{
class Bytes
{
public:
    Bytes(const CinepakByte* data, unsigned long size) : next_(data), left_(size) {}

    const CinepakByte* Take(unsigned long count)
    {
        if (count > left_)
            return 0;
        const CinepakByte* start = next_;
        if (count)
            next_ += count;
        left_ -= count;
        return start;
    }

    unsigned long Left() const { return left_; }

private:
    const CinepakByte* next_;
    unsigned long left_;
};

unsigned int Be16(const CinepakByte* data)
{
    return (static_cast<unsigned int>(data[0]) << 8) | data[1];
}

unsigned long Be24(const CinepakByte* data)
{
    return (static_cast<unsigned long>(data[0]) << 16) | Be16(data + 1);
}

// Flags and vector indices are interleaved. Load each new flag word from
// the same cursor that supplies the indices.
class Flags
{
public:
    explicit Flags(Bytes& input) : input_(input), value_(0), remaining_(0) {}

    bool Next(bool& bit)
    {
        if (!remaining_)
        {
            const CinepakByte* word = input_.Take(4);
            if (!word)
                return false;
            value_ = (Be24(word) << 8) | word[3];
            remaining_ = 32;
        }
        bit = ((value_ >> --remaining_) & 1) != 0;
        return true;
    }

private:
    Bytes& input_;
    unsigned long value_;
    unsigned int remaining_;
};

int SignedByte(CinepakByte byte)
{
    return byte < 128 ? byte : static_cast<int>(byte) - 256;
}

CinepakByte Clip(int value)
{
    if (value < 0)
        return 0;
    if (value > 255)
        return 255;
    return static_cast<CinepakByte>(value);
}
}

CinepakDecoder::CinepakDecoder()
    : damage_(), pixels_(0), palette_(0), renderer_(0), width_(0), height_(0), stride_(0),
      ready_(false), previousFrame_(false)
{
}

void CinepakDecoder::ClearDamage()
{
    damage_.Clear(palette_ || renderer_, height_);
}

CinepakResult CinepakDecoder::Reset(CinepakByte* pixels, unsigned long bytes,
                                   unsigned int width, unsigned int height, unsigned long stride,
                                   PaletteRenderer* renderer)
{
    return Bind(pixels, bytes, width, height, stride, 0, renderer);
}

CinepakResult CinepakDecoder::ResetIndexed(CinepakByte* pixels, unsigned long bytes,
                                          unsigned int width, unsigned int height,
                                          unsigned long stride, const CinepakByte* palette,
                                          unsigned int entries)
{
    if (!palette || entries != PaletteEntries)
    {
        ready_ = false;
        return CinepakInvalid;
    }
    return Bind(pixels, bytes, width, height, stride, palette, 0);
}

CinepakResult CinepakDecoder::Bind(CinepakByte* pixels, unsigned long bytes,
                                  unsigned int width, unsigned int height,
                                  unsigned long stride, const CinepakByte* palette,
                                  PaletteRenderer* renderer)
{
    ready_ = false;
    previousFrame_ = false;
    if (!pixels || !width || !height)
        return CinepakInvalid;
    if (width > 65535U || height > 65535U || (width & 3) || (height & 3))
        return CinepakUnsupported;
    const unsigned int pixelBytes = palette ? 1 : 3;
    const unsigned long row = static_cast<unsigned long>(pixelBytes) * width;
    if (stride < row || bytes < row || height - 1UL > (bytes - row) / stride)
        return CinepakInvalid;

    for (unsigned int strip = 0; strip < MaxStrips; ++strip)
    {
        Books& books = books_[strip];
        // Scalar assignment activates the selected POD union member.
        if (palette)
        {
            books.indexed.v1[0].defined = false;
            for (unsigned int index = 0; index < 256; ++index)
            {
                books.indexed.v1[index] = IndexedV1();
                books.indexed.v4[index] = IndexedV4();
            }
        }
        else
        {
            books.rgb.v1[0].defined = false;
            for (unsigned int index = 0; index < 256; ++index)
            {
                books.rgb.v1[index] = Vector();
                books.rgb.v4[index] = Vector();
            }
        }
    }
    pixels_ = pixels;
    palette_ = palette;
    renderer_ = renderer;
    width_ = width;
    height_ = height;
    stride_ = stride;
    ClearDamage();
    damage_.full = true;
    ready_ = true;
    return CinepakOk;
}

bool CinepakDecoder::LoadBook(Books& books, unsigned int kind,
                             const CinepakByte* data, unsigned long size)
{
    Bytes input(data, size);
    Flags flags(input);
    const bool selective = (kind & 1) != 0;
    const bool gray = (kind & 4) != 0;
    const bool v1 = (kind & 2) != 0;
    Vector* rgb = palette_ ? 0 : (v1 ? books.rgb.v1 : books.rgb.v4);
    const unsigned int entryBytes = gray ? 4 : 6;
#ifdef CINEMA_CINEPAK_PROBE
    ++cinepakProbe.bookChunks;
    unsigned int updatedEntries = 0;
#endif

    for (unsigned int index = 0; index < 256; ++index)
    {
        // Selective updates may omit trailing groups of 32 entries.
        if (selective && !(index & 31) && !input.Left())
            break;
        bool update = true;
        if (selective && !flags.Next(update))
            return false;
        if (!update)
            continue;
        if (!selective && !input.Left())
            break;

        const CinepakByte* entry = input.Take(entryBytes);
        if (!entry)
            return false;
#ifdef CINEMA_CINEPAK_PROBE
        ++updatedEntries;
        const CinepakProbe::Clock::time_point conversionStart = CinepakProbe::Clock::now();
#endif
        const int u = gray ? 0 : SignedByte(entry[4]);
        const int v = gray ? 0 : SignedByte(entry[5]);
        // Explicit truncation toward zero for negative odd chroma in C++98.
        const int halfU = u < 0 ? -((-u) / 2) : u / 2;
        CinepakByte* pixels = rgb ? rgb[index].pixels :
            (v1 ? books.indexed.v1[index].rows : books.indexed.v4[index].pixels);
        for (unsigned int i = 0; i < 4; ++i)
        {
            const int y = entry[i];
            const unsigned int red = Clip(y + 2 * v);
            const unsigned int green = Clip(y - halfU - v);
            const unsigned int blue = Clip(y + 2 * u);
            if (palette_)
            {
                const CinepakByte color = palette_[((red & 0xf0) << 4) | (green & 0xf0) | (blue >> 4)];
                if (v1)
                    pixels[2 * i] = pixels[2 * i + 1] = color;
                else
                    pixels[i] = color;
            }
            else
            {
                pixels[3 * i] = red;
                pixels[3 * i + 1] = green;
                pixels[3 * i + 2] = blue;
                if (renderer_)
                    rgb[index].keys[i] = renderer_->Prepare(pixels + 3 * i);
            }
        }
#ifdef CINEMA_CINEPAK_PROBE
        cinepakProbe.conversion += CinepakProbe::Clock::now() - conversionStart;
#endif
        if (rgb)
            rgb[index].defined = true;
        else if (v1)
            books.indexed.v1[index].defined = true;
        else
            books.indexed.v4[index].defined = true;
    }
#ifdef CINEMA_CINEPAK_PROBE
    if (kind & 2)
        cinepakProbe.v1Entries += updatedEntries;
    else
        cinepakProbe.v4Entries += updatedEntries;
#endif
    return input.Left() == 0;
}

void CinepakDecoder::DrawRgbVector(const Vector& vector, CinepakByte* destination,
                                   unsigned int scale)
{
    for (unsigned int y = 0; y < 2 * scale; ++y)
    {
        CinepakByte* row = destination + stride_ * y;
        const CinepakByte* colors = vector.pixels + 6 * (scale == 2 ? y >> 1 : y);
        for (unsigned int x = 0; x < 2 * scale; ++x)
        {
            const CinepakByte* color = colors + 3 * (scale == 2 ? x >> 1 : x);
            *row++ = color[0];
            *row++ = color[1];
            *row++ = color[2];
        }
    }
}

template<bool Indexed>
bool CinepakDecoder::DrawStrip(const Books& books, unsigned int mode, const CinepakByte* data,
                              unsigned long size, unsigned int top, unsigned int bottom)
{
    Bytes input(data, size);
    Flags flags(input);
    for (unsigned int y = top; y < bottom; y += 4)
    {
        if (!damage_.full && mode != 0x31)
            damage_.MarkBand(y, 0, width_);
        for (unsigned int x = 0; x < width_; x += 4)
        {
            if (mode == 0x31)
            {
                bool update;
                if (!flags.Next(update))
                    return false;
                if (!update)
                {
                    if (!previousFrame_)
                        return false;
#ifdef CINEMA_CINEPAK_PROBE
                    ++cinepakProbe.skipped;
#endif
                    continue;
                }
                if (!damage_.full)
                    damage_.MarkBand(y, x, x + 4);
            }

            bool detail = false;
            if (mode != 0x32 && !flags.Next(detail))
                return false;
            const CinepakByte* indices = input.Take(detail ? 4 : 1);
            if (!indices)
                return false;
            CinepakByte* block = pixels_ + y * stride_ + static_cast<unsigned long>(x) * (Indexed ? 1 : 3);
            if (!detail)
            {
                if (Indexed)
                {
                    const IndexedV1& vector = books.indexed.v1[indices[0]];
                    if (!vector.defined)
                        return false;
                    for (unsigned int pair = 0; pair < 2; ++pair)
                    {
                        const CinepakByte* colors = vector.rows + 4 * pair;
                        CinepakByte* top = block + 2 * pair * stride_;
                        CinepakByte* bottom = top + stride_;
                        top[0] = bottom[0] = colors[0];
                        top[1] = bottom[1] = colors[1];
                        top[2] = bottom[2] = colors[2];
                        top[3] = bottom[3] = colors[3];
                    }
                }
                else
                {
                    const Vector& vector = books.rgb.v1[indices[0]];
                    if (!vector.defined)
                        return false;
                    DrawRgbVector(vector, block, 2);
                    if (renderer_)
                        renderer_->DrawVector(vector.keys, x, y, 2);
                }
#ifdef CINEMA_CINEPAK_PROBE
                ++cinepakProbe.v1;
#endif
                continue;
            }

            for (unsigned int quadrant = 0; quadrant < 4; ++quadrant)
            {
                CinepakByte* destination = block + (quadrant & 1) * (Indexed ? 2 : 6) +
                    (quadrant >> 1) * 2 * stride_;
                if (Indexed)
                {
                    const IndexedV4& vector = books.indexed.v4[indices[quadrant]];
                    if (!vector.defined)
                        return false;
                    destination[0] = vector.pixels[0];
                    destination[1] = vector.pixels[1];
                    destination[stride_] = vector.pixels[2];
                    destination[stride_ + 1] = vector.pixels[3];
                }
                else
                {
                    const Vector& vector = books.rgb.v4[indices[quadrant]];
                    if (!vector.defined)
                        return false;
                    DrawRgbVector(vector, destination, 1);
                    if (renderer_)
                        renderer_->DrawVector(vector.keys, x + 2 * (quadrant & 1),
                                              y + 2 * (quadrant >> 1), 1);
                }
            }
#ifdef CINEMA_CINEPAK_PROBE
            ++cinepakProbe.v4;
#endif
        }
    }
    // Some encoders pad vector chunks by one byte.
    return input.Left() == 0 || (input.Left() == 1 && *input.Take(1) == 0);
}

CinepakResult CinepakDecoder::Decode(const CinepakByte* data, unsigned long size)
{
    if (!ready_)
        return CinepakInvalid;
    if (!size)
        return previousFrame_ ? CinepakOk : CinepakInvalid;

    ready_ = false;
    if (!data || size < 10)
        return CinepakInvalid;
    const unsigned long encoded = Be24(data + 1);
    if (encoded < 10 || encoded > size ||
        (encoded != size && (size - encoded != 1 || data[encoded] != 0)))
        return CinepakInvalid;
    const unsigned int count = Be16(data + 8);
    if (Be16(data + 4) != width_ || Be16(data + 6) != height_ ||
        count > MaxStrips || (data[0] & ~1U))
        return CinepakUnsupported;
    if (!count)
    {
        if (!previousFrame_ || encoded != 10)
            return CinepakInvalid;
        ready_ = true;
        return CinepakOk;
    }

    const bool inherit = !(data[0] & 1);
    Bytes frame(data + 10, encoded - 10);
    unsigned int top = 0;
    for (unsigned int n = 0; n < count; ++n)
    {
        const CinepakByte* strip = frame.Take(12);
        if (!strip)
            return CinepakInvalid;
        const unsigned long stripSize = Be24(strip + 1);
        const unsigned int y0 = Be16(strip + 4);
        const unsigned long y1 = Be16(strip + 8) + (y0 ? 0UL : top);
        if (stripSize < 12)
            return CinepakInvalid;
        const CinepakByte* body = frame.Take(stripSize - 12);
        if (!body)
            return CinepakInvalid;
        if ((strip[0] != 0x10 && strip[0] != 0x11) ||
            (y0 && y0 != top) || Be16(strip + 6) || Be16(strip + 10) != width_ ||
            y1 <= top || y1 > height_ || (y1 & 3))
            return CinepakUnsupported;

        Books& books = books_[n];
        if (n && inherit)
        {
            if (palette_)
                books.indexed = books_[n - 1].indexed;
            else
                books = books_[n - 1];
        }

        Bytes chunks(body, stripSize - 12);
        bool drawn = false;
        while (chunks.Left())
        {
            const CinepakByte* header = chunks.Take(4);
            if (!header)
                return CinepakInvalid;
            const unsigned long length = Be24(header + 1);
            if (length < 4 || drawn)
                return CinepakInvalid;
            const CinepakByte* payload = chunks.Take(length - 4);
            if (!payload)
                return CinepakInvalid;

            const unsigned int kind = header[0];
            if (kind >= 0x20 && kind <= 0x27)
            {
                if (!LoadBook(books, kind, payload, length - 4))
                    return CinepakInvalid;
            }
            else if (kind >= 0x30 && kind <= 0x32)
            {
                const unsigned int bottom = static_cast<unsigned int>(y1);
                const bool valid = palette_ ?
                    DrawStrip<true>(books, kind, payload, length - 4, top, bottom) :
                    DrawStrip<false>(books, kind, payload, length - 4, top, bottom);
                if (!valid)
                    return CinepakInvalid;
                drawn = true;
            }
            else
                return CinepakUnsupported;
        }
        if (!drawn)
            return CinepakInvalid;
        top = static_cast<unsigned int>(y1);
    }
    if (frame.Left() || top != height_)
        return CinepakInvalid;
    previousFrame_ = true;
    ready_ = true;
    return CinepakOk;
}
}
