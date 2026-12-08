#ifndef CINEMA_SMC_PROBE_H
#define CINEMA_SMC_PROBE_H

#include "palette_render.h"
#include "video_decoder.h"

namespace cinema
{
// Standalone benchmark decoder for AVI files with a fixed source palette.
class SmcProbeDecoder : public VideoDecoder
{
public:
    void Reset(VideoByte* rgb, VideoByte* indices, unsigned int width, unsigned int height,
               PaletteRenderer* renderer, const PaletteRgb* palette)
    {
        rgb_ = rgb;
        indices_ = indices;
        width_ = width;
        height_ = height;
        renderer_ = renderer;
        for (unsigned int i = 0; i < 256; ++i)
            palette_[i] = palette[i];
        previous_ = false;
        for (unsigned int i = 0; i < 3; ++i)
            tableEntries_[i] = 0;
        damage_.Clear(false, height_);
        for (unsigned long i = 0; i < static_cast<unsigned long>(width_) * height_; ++i)
        {
            indices_[i] = 0;
            rgb_[3 * i] = palette_[0].red;
            rgb_[3 * i + 1] = palette_[0].green;
            rgb_[3 * i + 2] = palette_[0].blue;
        }
    }

    VideoResult Decode(const VideoByte* data, unsigned long size)
    {
        if (!data || size < 4)
            return VideoInvalid;
        const unsigned long declared = (static_cast<unsigned long>(data[1]) << 16) |
                                       (static_cast<unsigned long>(data[2]) << 8) | data[3];
        if (declared != size)
            return VideoInvalid;
        const VideoByte* next = data + 4;
        const VideoByte* end = data + size;
        const unsigned int blocksAcross = width_ / 4;
        const unsigned long blocks = static_cast<unsigned long>(blocksAcross) * (height_ / 4);
        unsigned long block = 0;
        unsigned int written[3] = { 0, 0, 0 };
        const bool direct = renderer_ && renderer_->Direct();
        if (direct)
            for (unsigned int i = 0; i < 256; ++i)
                keys_[i] = renderer_->Prepare(reinterpret_cast<const VideoByte*>(&palette_[i]));

        while (block < blocks)
        {
            if (next == end)
                return VideoInvalid;
            const unsigned int opcode = *next++;
            const unsigned int mode = opcode >> 4;
            unsigned int count = 1 + (opcode & 15);
            if (mode < 8 && (mode & 1))
            {
                if (next == end)
                    return VideoInvalid;
                count = 1 + *next++;
            }
            if (mode == 4 || mode == 5)
                count *= 2;
            if (count > blocks - block)
                return VideoInvalid;
            if (mode < 2)
            {
                if (!previous_)
                    return VideoInvalid;
                block += count;
                continue;
            }

            unsigned int repeat = 0;
            VideoByte solid = 0;
            const VideoByte* colours = 0;
            unsigned int perBlock = 0;
            if (mode < 6)
            {
                repeat = mode < 4 ? 1 : 2;
                if (block < repeat)
                    return VideoInvalid;
            }
            else if (mode < 8)
            {
                if (next == end)
                    return VideoInvalid;
                solid = *next++;
            }
            else if (mode < 14)
            {
                const unsigned int table = (mode - 8) / 2;
                perBlock = 2 * (table + 1);
                const unsigned int entries = 2U << table;
                VideoByte* entriesStart = tables_ + 256 * (entries - 2);
                if (mode & 1)
                {
                    if (next == end || *next >= tableEntries_[table])
                        return VideoInvalid;
                    colours = entriesStart + entries * *next++;
                }
                else
                {
                    if (end - next < static_cast<int>(entries))
                        return VideoInvalid;
                    // The write cursor restarts each frame. Encoders can still
                    // reference entries left in the table by previous frames.
                    const unsigned int index = written[table]++ & 255;
                    if (index >= tableEntries_[table])
                        tableEntries_[table] = index + 1;
                    VideoByte* entry = entriesStart + entries * index;
                    for (unsigned int i = 0; i < entries; ++i)
                        entry[i] = *next++;
                    colours = entry;
                }
            }
            else if (mode == 14)
                perBlock = 16;
            else
                return VideoUnsupported;

            if (end - next < static_cast<int>(count * perBlock))
                return VideoInvalid;
            for (unsigned int i = 0; i < count; ++i, ++block, next += perBlock)
            {
                VideoByte pixels[16];
                if (repeat)
                {
                    const unsigned long source = block - repeat;
                    const VideoByte* from = indices_ + 4 * (source / blocksAcross) * width_ +
                                            4 * (source % blocksAcross);
                    for (unsigned int p = 0; p < 16; ++p)
                        pixels[p] = from[(p / 4) * width_ + p % 4];
                }
                else if (mode < 8)
                    for (unsigned int p = 0; p < 16; ++p)
                        pixels[p] = solid;
                else if (mode == 14)
                    for (unsigned int p = 0; p < 16; ++p)
                        pixels[p] = next[p];
                else if (perBlock == 2)
                    for (unsigned int p = 0; p < 16; ++p)
                        pixels[p] = colours[(next[p / 8] >> (7 - p % 8)) & 1];
                else if (perBlock == 4)
                    for (unsigned int p = 0; p < 16; ++p)
                        pixels[p] = colours[(next[p / 4] >> (6 - 2 * (p % 4))) & 3];
                else
                {
                    const unsigned long upper = (static_cast<unsigned long>(next[0]) << 16) |
                        ((next[1] & 0xf0UL) << 8) | (static_cast<unsigned long>(next[2]) << 4) |
                        (next[3] >> 4);
                    const unsigned long lower = (static_cast<unsigned long>(next[4]) << 16) |
                        ((next[5] & 0xf0UL) << 8) | ((next[1] & 15UL) << 8) |
                        ((next[3] & 15UL) << 4) | (next[5] & 15);
                    for (unsigned int p = 0; p < 8; ++p)
                    {
                        pixels[p] = colours[(upper >> (21 - 3 * p)) & 7];
                        pixels[8 + p] = colours[(lower >> (21 - 3 * p)) & 7];
                    }
                }
                Paint(pixels, 4 * (block % blocksAcross), 4 * (block / blocksAcross),
                      direct ? keys_ : 0);
            }
        }
        previous_ = true;
        return next == end ? VideoOk : VideoInvalid;
    }

    const VideoDamage& Damage() const { return damage_; }
    void ClearDamage() { damage_.Clear(true, height_); }

private:
    void Paint(const VideoByte* pixels, unsigned int x, unsigned int y, const unsigned short* keys)
    {
        for (unsigned int row = 0; row < 4; ++row)
        {
            VideoByte* index = indices_ + static_cast<unsigned long>(y + row) * width_ + x;
            VideoByte* rgb = rgb_ + 3UL * (index - indices_);
            for (unsigned int col = 0; col < 4; ++col)
            {
                const VideoByte pixel = pixels[4 * row + col];
                index[col] = pixel;
                const PaletteRgb& colour = palette_[pixel];
                *rgb++ = colour.red;
                *rgb++ = colour.green;
                *rgb++ = colour.blue;
            }
        }
        if (keys)
            for (unsigned int row = 0; row < 4; row += 2)
                for (unsigned int col = 0; col < 4; col += 2)
                {
                    const VideoByte* tile = pixels + 4 * row + col;
                    const unsigned short quad[] = {
                        keys[tile[0]], keys[tile[1]], keys[tile[4]], keys[tile[5]]
                    };
                    renderer_->DrawVector(quad, x + col, y + row, 1);
                }
        if (!damage_.full)
            damage_.MarkBand(y, x, x + 4);
    }

    VideoByte* rgb_;
    VideoByte* indices_;
    unsigned int width_;
    unsigned int height_;
    PaletteRenderer* renderer_;
    PaletteRgb palette_[256];
    unsigned short keys_[256];
    VideoByte tables_[256 * (2 + 4 + 8)];
    unsigned int tableEntries_[3];
    VideoDamage damage_;
    bool previous_;
};
}
#endif
