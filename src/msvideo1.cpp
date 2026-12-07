#include "msvideo1.h"

namespace cinema
{
namespace
{
unsigned int ReadColour(const VideoByte* data, unsigned int bytes)
{
    return bytes == 1 ? data[0] : data[0] | (static_cast<unsigned int>(data[1]) << 8);
}

VideoByte Expand5(unsigned int value)
{
    value &= 31;
    return static_cast<VideoByte>((value << 3) | (value >> 2));
}
}

MsVideo1Decoder::MsVideo1Decoder()
    : rgb_(0), indices_(0), width_(0), height_(0), bits_(0), stride_(0),
      renderer_(0), damage_(), ready_(false), previous_(false)
{
}

VideoResult MsVideo1Decoder::Reset(VideoByte* rgb, unsigned long rgbBytes,
                                   unsigned int width, unsigned int height,
                                   unsigned long stride, unsigned int bits,
                                   PaletteRenderer* renderer, VideoByte* indices,
                                   unsigned long indexBytes, const PaletteRgb* palette)
{
    ready_ = previous_ = false;
    if (!width || !height || width > 65535U || height > 65535U ||
        (width & 3) || (height & 3) || (bits != 8 && bits != 16))
        return VideoUnsupported;
    const unsigned long row = 3UL * width;
    if (!rgb || stride < row || rgbBytes < row || height - 1UL > (rgbBytes - row) / stride ||
        (bits == 8 && (!indices || !palette || indexBytes / width < height)))
        return VideoInvalid;
    rgb_ = rgb;
    indices_ = bits == 8 ? indices : 0;
    width_ = width;
    height_ = height;
    bits_ = bits;
    stride_ = stride;
    renderer_ = renderer;
    if (indices_)
        for (unsigned int i = 0; i < 256; ++i)
            palette_[i] = palette[i];
    ClearDamage();
    damage_.full = true;
    ready_ = true;
    return VideoOk;
}

void MsVideo1Decoder::PaintBlock(unsigned int x, unsigned int y, unsigned int mask,
                                 const unsigned int* colours, unsigned int count)
{
    PaletteRgb rgb[8];
    unsigned short keys[8];
    const bool direct = renderer_ && renderer_->Direct();
    for (unsigned int i = 0; i < count; ++i)
    {
        const unsigned int colour = colours[i];
        if (indices_)
            rgb[i] = palette_[colour];
        else
        {
            rgb[i].red = Expand5(colour >> 10);
            rgb[i].green = Expand5(colour >> 5);
            rgb[i].blue = Expand5(colour);
        }
        if (direct)
            keys[i] = renderer_->Prepare(reinterpret_cast<const VideoByte*>(&rgb[i]));
    }

    unsigned short blockKeys[16];
    for (unsigned int row = 0; row < 4; ++row)
    {
        VideoByte* destination = rgb_ + (y + 3 - row) * stride_ + 3UL * x;
        VideoByte* index = indices_ ? indices_ + (y + 3 - row) * static_cast<unsigned long>(width_) + x : 0;
        for (unsigned int col = 0; col < 4; ++col)
        {
            unsigned int pick = 0;
            if (count > 1)
                pick = (mask & 1) ? 0 : 1;
            if (count == 8)
                pick += (row / 2) * 4 + (col / 2) * 2;
            if (index)
                index[col] = static_cast<VideoByte>(colours[pick]);
            *destination++ = rgb[pick].red;
            *destination++ = rgb[pick].green;
            *destination++ = rgb[pick].blue;
            if (direct)
                blockKeys[4 * (3 - row) + col] = keys[pick];
            mask >>= 1;
        }
    }
    if (direct)
    {
        if (count == 1)
            renderer_->DrawVector(blockKeys, x, y, 2);
        else
        {
            for (unsigned int row = 0; row < 4; row += 2)
                for (unsigned int col = 0; col < 4; col += 2)
                {
                    const unsigned short* start = blockKeys + 4 * row + col;
                    const unsigned short quad[] = { start[0], start[1], start[4], start[5] };
                    renderer_->DrawVector(quad, x + col, y + row, 1);
                }
        }
    }
    if (!damage_.full)
        damage_.MarkBand(y, x, x + 4);
}

VideoResult MsVideo1Decoder::Decode(const VideoByte* data, unsigned long size)
{
    if (!ready_)
        return VideoInvalid;
    if (!size)
        return previous_ ? VideoOk : VideoInvalid;
    ready_ = false;
    if (!data)
        return VideoInvalid;

    const unsigned int columns = width_ / 4;
    const unsigned long blocks = static_cast<unsigned long>(columns) * (height_ / 4);
    const unsigned int colourBytes = bits_ / 8;
    unsigned long block = 0;
    unsigned int x = 0, y = height_ - 4;
    while (block < blocks)
    {
        if (size < 2)
            return VideoInvalid;
        const unsigned int low = data[0], high = data[1];
        const unsigned int word = low | (high << 8);
        data += 2;
        size -= 2;

        if ((high & 0xfc) == 0x84)
        {
            const unsigned int skip = word & 0x3ff;
            if (!previous_ || !skip || skip > blocks - block)
                return VideoInvalid;
            block += skip;
            if (block < blocks)
            {
                x = (block % columns) * 4;
                y = height_ - 4 - (block / columns) * 4;
            }
            continue;
        }

        unsigned int colours[8];
        unsigned int count = 1;
        if (high < 0x80 || (bits_ == 8 && high >= 0x90))
        {
            if (size < 2U * colourBytes)
                return VideoInvalid;
            count = (bits_ == 8 ? high >= 0x90 : (data[1] & 0x80) != 0) ? 8 : 2;
            if (size < count * colourBytes)
                return VideoInvalid;
            for (unsigned int i = 0; i < count; ++i)
                colours[i] = ReadColour(data + i * colourBytes, colourBytes);
            data += count * colourBytes;
            size -= count * colourBytes;
        }
        else
            colours[0] = bits_ == 8 ? low : word;

        PaintBlock(x, y, word, colours, count);
        ++block;
        x += 4;
        if (x == width_)
        {
            x = 0;
            if (y)
                y -= 4;
        }
    }
    // Video 1 encoders may append a zero end marker or a single pad byte.
    if (size > 2 || (size && data[0]) || (size == 2 && data[1]))
        return VideoInvalid;
    ready_ = previous_ = true;
    return VideoOk;
}

VideoResult MsVideo1Decoder::ChangePalette(const VideoByte* data, unsigned long size)
{
    if (!ready_ || !indices_ || !data || size < 4)
        return VideoInvalid;
    const unsigned int first = data[0];
    const unsigned int count = data[1] ? data[1] : 256;
    if (first + count > 256 || size != 4UL + 4UL * count)
        return VideoInvalid;
    for (unsigned int i = 0; i < count; ++i)
    {
        const VideoByte* entry = data + 4 + 4 * i;
        palette_[first + i].red = entry[0];
        palette_[first + i].green = entry[1];
        palette_[first + i].blue = entry[2];
    }
    if (previous_)
    {
        for (unsigned int y = 0; y < height_; ++y)
        {
            VideoByte* row = rgb_ + y * stride_;
            const VideoByte* index = indices_ + static_cast<unsigned long>(y) * width_;
            for (unsigned int x = 0; x < width_; ++x)
            {
                const PaletteRgb& colour = palette_[index[x]];
                *row++ = colour.red;
                *row++ = colour.green;
                *row++ = colour.blue;
            }
        }
        if (renderer_ && renderer_->Direct())
            renderer_->Render(rgb_, width_, height_, stride_);
        damage_.full = true;
    }
    return VideoOk;
}
}
