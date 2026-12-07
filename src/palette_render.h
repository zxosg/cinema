#ifndef CINEMA_PALETTE_RENDER_H
#define CINEMA_PALETTE_RENDER_H

namespace cinema
{
typedef unsigned char PaletteByte;
struct PaletteRgb { PaletteByte red, green, blue; };
enum PaletteMode { PaletteNearest, PaletteBayer2, PaletteBayer4, PaletteBilinear4 };

struct PalettePattern
{
    PaletteByte first, second, coverage, valid;
};

PalettePattern MatchPalette(const PaletteRgb* palette, int red, int green, int blue);
PaletteByte BayerPixel(const PalettePattern& pattern, PaletteMode mode,
                       unsigned int x, unsigned int y);

// Lightweight target probe for the optional ARM packed writers.
bool VerifyPaletteWriters();

class PaletteRenderer
{
public:
    // The caller supplies 1 << (3 * bits) zeroed patterns for RGB444 or
    // RGB555. An expanded cache needs 16 bytes plus a zeroed flag per entry.
    PaletteRenderer(const PaletteRgb* colours, const PaletteByte* nearest,
                    unsigned int bits, PalettePattern* patterns,
                    PaletteByte* tiles = 0, PaletteByte* tileValid = 0);

    void InvalidatePalette();
    // Load packed (first, second, coverage) triples in RGB key order.
    // The caller must verify that the table matches the bound palette.
    void PrimeMatches(const PaletteByte* matches);
    // For direct rendering, bind a native-sized or exactly doubled surface.
    // The caller owns the buffers and redraws retained RGB after a rebind.
    void Bind(PaletteByte* pixels, unsigned int width, unsigned int height, unsigned long stride,
              unsigned int scale, PaletteMode mode);
    unsigned short Prepare(const PaletteByte* rgb);
    // V1 uses sourceSide=2 for each quadrant colour and V4 uses 1.
    // Coordinates are anchored to the image, independent of screen position.
    void DrawVector(const unsigned short* keys, unsigned int x, unsigned int y,
                    unsigned int sourceSide);
    void Render(const PaletteByte* rgb, unsigned int sourceWidth, unsigned int sourceHeight,
                unsigned long sourceStride);
    bool Direct() const { return scale_ != 0; }

private:
    void InvalidateTiles();
    PalettePattern Pattern(unsigned int key);
    const PaletteByte* Tile(unsigned int key);
    void DrawTile(unsigned int key, unsigned int x, unsigned int y, unsigned int side);

    const PaletteRgb* colours_;
    const PaletteByte* nearest_;
    unsigned int bits_;
    PalettePattern* patterns_;
    PaletteByte* tiles_;
    PaletteByte* tileValid_;
    PaletteByte* pixels_;
    unsigned int width_, height_;
    unsigned long stride_;
    unsigned int scale_;
    PaletteMode mode_;
};
}
#endif
