#ifndef CINEMA_MSVIDEO1_H
#define CINEMA_MSVIDEO1_H

#include "palette_render.h"
#include "video_decoder.h"

namespace cinema
{
class MsVideo1Decoder : public VideoDecoder
{
public:
    MsVideo1Decoder();

    // Indexed streams require an RGB palette and width*height bytes of
    // persistent index storage. Both formats retain RGB24 for zoom changes.
    VideoResult Reset(VideoByte* rgb, unsigned long rgbBytes, unsigned int width,
                      unsigned int height, unsigned long stride, unsigned int bits,
                      PaletteRenderer* renderer, VideoByte* indices = 0,
                      unsigned long indexBytes = 0, const PaletteRgb* palette = 0);
    VideoResult Decode(const VideoByte* data, unsigned long size);
    VideoResult ChangePalette(const VideoByte* data, unsigned long size);
    const VideoDamage& Damage() const { return damage_; }
    void ClearDamage() { damage_.Clear(true, height_); }

private:
    void PaintBlock(unsigned int x, unsigned int y, unsigned int mask,
                    const unsigned int* colours, unsigned int colourCount);

    VideoByte* rgb_;
    VideoByte* indices_;
    unsigned int width_, height_, bits_;
    unsigned long stride_;
    PaletteRenderer* renderer_;
    PaletteRgb palette_[256];
    VideoDamage damage_;
    bool ready_, previous_;
};
}
#endif
