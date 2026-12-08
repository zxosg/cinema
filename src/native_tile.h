#ifndef CINEMA_NATIVE_TILE_H
#define CINEMA_NATIVE_TILE_H

#include "video_decoder.h"

namespace cinema
{
// PNT reconstructs a top-down index surface, four rows per tile.
class NativeTileDecoder : public VideoDecoder
{
public:
    enum { DictionaryBytes = 256 * 16 };
    explicit NativeTileDecoder(bool fourColours = false)
        : frame_(0), width_(0), height_(0), ready_(false), maxMode_(fourColours ? 5 : 4) {}

    VideoResult Reset(VideoByte* frame, unsigned int width, unsigned int height)
    {
        ready_ = false;
        frame_ = 0;
        if (!frame || !width || !height || ((width | height) & 3))
            return VideoInvalid;
        frame_ = frame;
        width_ = width;
        height_ = height;
        damage_.Clear(false, height);
        return VideoOk;
    }

    VideoResult Decode(const VideoByte* data, unsigned long size)
    {
        const bool previous = ready_;
        ready_ = false;
        if (!frame_ || !data || !size || data[0] > 1)
            return VideoInvalid;
        const bool key = *data++ == 1;
        const bool compareKey = key && previous && !damage_.full;
        --size;
        if (key)
        {
            if (size < DictionaryBytes)
                return VideoInvalid;
            for (unsigned int i = 0; i < DictionaryBytes; ++i)
                dictionary_[i] = data[i];
            data += DictionaryBytes;
            size -= DictionaryBytes;
            if (!previous)
                damage_.full = true;
        }
        else if (!previous)
            return VideoInvalid;

        const unsigned int across = width_ / 4;
        unsigned long remaining = static_cast<unsigned long>(across) * (height_ / 4);
        unsigned int x = 0, y = 0;
        while (remaining)
        {
            if (!size)
                return VideoInvalid;
            const unsigned int opcode = *data++;
            --size;
            const unsigned int mode = opcode >> 5;
            const unsigned int count = 1 + (opcode & 31);
            if (count > remaining || mode > maxMode_ || (mode == 0 && key))
                return VideoInvalid;
            static const unsigned char TileBytes[] = { 0, 0, 16, 4, 1, 8 };
            const unsigned int payload = mode == 1 ? 1 : count * TileBytes[mode];
            if (payload > size)
                return VideoInvalid;
            const VideoByte* source = data;
            data += payload;
            size -= payload;
            remaining -= count;
            unsigned int left = count;
            while (left)
            {
                const unsigned int available = across - x;
                const unsigned int run = left < available ? left : available;
                if (mode)
                {
                    VideoByte* destination = frame_ + static_cast<unsigned long>(y) * width_ + 4 * x;
                    if (compareKey)
                        CompareKeyRun(destination, source, mode, run, y, 4 * x);
                    else
                    {
                        if (!damage_.full)
                            damage_.MarkBand(y, 4 * x, 4 * (x + run));
                        if (mode == 1)
                        {
                            const VideoByte colour = *source;
                            for (unsigned int row = 0; row < 4; ++row)
                                for (unsigned int column = 0; column < 4 * run; ++column)
                                    destination[static_cast<unsigned long>(row) * width_ + column] = colour;
                        }
                        else
                            for (unsigned int tile = 0; tile < run; ++tile, destination += 4)
                            {
                                if (mode == 2)
                                {
                                    CopyTile(destination, source);
                                    source += 16;
                                }
                                else if (mode == 4)
                                    CopyTile(destination, dictionary_ + 16 * *source++);
                                else if (mode == 5)
                                {
                                    WriteFourColours(destination, width_, source);
                                    source += 8;
                                }
                                else
                                {
                                    WriteMask(destination, width_, source);
                                    source += 4;
                                }
                            }
                    }
                }
                x += run;
                if (x == across)
                {
                    x = 0;
                    y += 4;
                }
                left -= run;
            }
        }
        ready_ = size == 0;
        return ready_ ? VideoOk : VideoInvalid;
    }

    const VideoDamage& Damage() const { return damage_; }
    void ClearDamage() { damage_.Clear(true, height_); }

private:
    static void WriteFourColours(VideoByte* out, unsigned int stride, const VideoByte* source)
    {
        for (unsigned int row = 0; row < 4; ++row)
        {
            const unsigned int mask = source[4 + row];
            VideoByte* pixels = out + static_cast<unsigned long>(row) * stride;
            pixels[0] = source[mask & 3];
            pixels[1] = source[(mask >> 2) & 3];
            pixels[2] = source[(mask >> 4) & 3];
            pixels[3] = source[mask >> 6];
        }
    }

    static void WriteMask(VideoByte* out, unsigned int stride, const VideoByte* source)
    {
        const VideoByte pair[] = { source[0], source[1] };
        unsigned int mask = source[2] | (source[3] << 8);
        for (unsigned int row = 0; row < 4; ++row)
            for (unsigned int column = 0; column < 4; ++column)
            {
                out[static_cast<unsigned long>(row) * stride + column] = pair[mask & 1];
                mask >>= 1;
            }
    }

    void CompareKeyRun(VideoByte* out, const VideoByte*& data, unsigned int mode,
                       unsigned int count, unsigned int y, unsigned int x)
    {
        VideoByte expanded[16];
        if (mode == 1)
            for (unsigned int i = 0; i < 16; ++i)
                expanded[i] = *data;
        for (unsigned int i = 0; i < count; ++i, out += 4, x += 4)
        {
            const VideoByte* tile = expanded;
            if (mode == 2)
            {
                tile = data;
                data += 16;
            }
            else if (mode == 4)
                tile = dictionary_ + 16 * *data++;
            else if (mode == 3)
            {
                WriteMask(expanded, 4, data);
                data += 4;
            }
            else if (mode == 5)
            {
                WriteFourColours(expanded, 4, data);
                data += 8;
            }

            for (unsigned int row = 0; row < 4; ++row)
            {
                const VideoByte* old = out + static_cast<unsigned long>(row) * width_;
                const VideoByte* next = tile + 4 * row;
                if (old[0] != next[0] || old[1] != next[1] || old[2] != next[2] || old[3] != next[3])
                {
                    CopyTile(out, tile);
                    damage_.MarkBand(y, x, x + 4);
                    break;
                }
            }
        }
    }

    void CopyTile(VideoByte* out, const VideoByte* source)
    {
        for (unsigned int row = 0; row < 4; ++row)
        {
            VideoByte* destination = out + static_cast<unsigned long>(row) * width_;
            destination[0] = source[4 * row];
            destination[1] = source[4 * row + 1];
            destination[2] = source[4 * row + 2];
            destination[3] = source[4 * row + 3];
        }
    }

    VideoByte* frame_;
    unsigned int width_, height_;
    VideoByte dictionary_[DictionaryBytes];
    VideoDamage damage_;
    bool ready_;
    const unsigned int maxMode_;
};
}
#endif
