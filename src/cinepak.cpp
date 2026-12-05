#include "cinepak.h"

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
    : damage_(), pixels_(0), palette_(0), width_(0), height_(0), pixelBytes_(3), stride_(0),
      ready_(false), previousFrame_(false)
{
}

void CinepakDecoder::ClearDamage()
{
    damage_.full = !palette_ || height_ / 4 > CinepakDamage::MaxBands;
    for (unsigned int band = 0; band < CinepakDamage::MaxBands; ++band)
        damage_.right[band] = 0;
}

void CinepakDecoder::MarkBand(unsigned int y, unsigned int left, unsigned int right)
{
    const unsigned int band = y / 4;
    if (!damage_.right[band] || left < damage_.left[band])
        damage_.left[band] = left;
    if (right > damage_.right[band])
        damage_.right[band] = right;
}

CinepakResult CinepakDecoder::Reset(CinepakByte* pixels, unsigned long bytes,
                                   unsigned int width, unsigned int height, unsigned long stride)
{
    return Bind(pixels, bytes, width, height, stride, 0);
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
    return Bind(pixels, bytes, width, height, stride, palette);
}

CinepakResult CinepakDecoder::Bind(CinepakByte* pixels, unsigned long bytes,
                                  unsigned int width, unsigned int height,
                                  unsigned long stride, const CinepakByte* palette)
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

    const Vector empty = Vector();
    for (unsigned int strip = 0; strip < MaxStrips; ++strip)
    {
        for (unsigned int index = 0; index < 256; ++index)
        {
            books_[strip].v1[index] = empty;
            books_[strip].v4[index] = empty;
        }
    }
    pixels_ = pixels;
    palette_ = palette;
    pixelBytes_ = pixelBytes;
    width_ = width;
    height_ = height;
    stride_ = stride;
    ClearDamage();
    damage_.full = true;
    ready_ = true;
    return CinepakOk;
}

bool CinepakDecoder::LoadBook(Vector* book, unsigned int kind,
                             const CinepakByte* data, unsigned long size)
{
    Bytes input(data, size);
    Flags flags(input);
    const bool selective = (kind & 1) != 0;
    const bool gray = (kind & 4) != 0;
    const unsigned int entryBytes = gray ? 4 : 6;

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
        const int u = gray ? 0 : SignedByte(entry[4]);
        const int v = gray ? 0 : SignedByte(entry[5]);
        // Explicit truncation toward zero for negative odd chroma in C++98.
        const int halfU = u < 0 ? -((-u) / 2) : u / 2;
        for (unsigned int i = 0; i < 4; ++i)
        {
            const int y = entry[i];
            const unsigned int red = Clip(y + 2 * v);
            const unsigned int green = Clip(y - halfU - v);
            const unsigned int blue = Clip(y + 2 * u);
            CinepakByte* pixels = book[index].pixels;
            if (palette_)
                pixels[i] = palette_[((red & 0xf0) << 4) | (green & 0xf0) | (blue >> 4)];
            else
            {
                pixels[3 * i] = red;
                pixels[3 * i + 1] = green;
                pixels[3 * i + 2] = blue;
            }
        }
        book[index].defined = true;
    }
    return input.Left() == 0;
}

void CinepakDecoder::DrawVector(const Vector& vector, CinepakByte* destination, unsigned int scale)
{
    if (palette_)
    {
        const CinepakByte* colors = vector.pixels;
        if (scale == 1)
        {
            destination[0] = colors[0];
            destination[1] = colors[1];
            destination[stride_] = colors[2];
            destination[stride_ + 1] = colors[3];
        }
        else
        {
            for (unsigned int y = 0; y < 4; ++y)
            {
                CinepakByte* row = destination + stride_ * y;
                const unsigned int pair = y & 2;
                row[0] = row[1] = colors[pair];
                row[2] = row[3] = colors[pair + 1];
            }
        }
        return;
    }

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

bool CinepakDecoder::DrawStrip(const Books& books, unsigned int mode, const CinepakByte* data,
                              unsigned long size, unsigned int top, unsigned int bottom)
{
    Bytes input(data, size);
    Flags flags(input);
    for (unsigned int y = top; y < bottom; y += 4)
    {
        if (!damage_.full && mode != 0x31)
            MarkBand(y, 0, width_);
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
                    continue;
                }
                if (!damage_.full)
                    MarkBand(y, x, x + 4);
            }

            bool detail = false;
            if (mode != 0x32 && !flags.Next(detail))
                return false;
            const CinepakByte* indices = input.Take(detail ? 4 : 1);
            if (!indices)
                return false;
            CinepakByte* block = pixels_ + y * stride_ + static_cast<unsigned long>(x) * pixelBytes_;
            if (!detail)
            {
                const Vector& vector = books.v1[indices[0]];
                if (!vector.defined)
                    return false;
                DrawVector(vector, block, 2);
                continue;
            }

            for (unsigned int quadrant = 0; quadrant < 4; ++quadrant)
            {
                const Vector& vector = books.v4[indices[quadrant]];
                if (!vector.defined)
                    return false;
                DrawVector(vector, block + (quadrant & 1) * 2 * pixelBytes_ +
                           (quadrant >> 1) * 2 * stride_, 1);
            }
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
            books = books_[n - 1];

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
                if (!LoadBook((kind & 2) ? books.v1 : books.v4, kind, payload, length - 4))
                    return CinepakInvalid;
            }
            else if (kind >= 0x30 && kind <= 0x32)
            {
                if (!DrawStrip(books, kind, payload, length - 4, top,
                               static_cast<unsigned int>(y1)))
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
