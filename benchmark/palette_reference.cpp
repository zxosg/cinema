// Render 320x240 RGB24 input with the portable palette renderer.
#include "palette_render.h"
#include "epoc/stock_palette.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace cinema;

static bool ReadExact(const char* path, char* output, std::size_t size)
{
    std::ifstream input(path, std::ios::binary);
    return input.read(output, size) && input.peek() == std::char_traits<char>::eof();
}

static void HoldTiles(const std::vector<PaletteByte>& rgb, std::vector<PaletteByte>& indices,
                      std::vector<PaletteByte>& reference, std::vector<PaletteByte>& displayed,
                      unsigned int width, unsigned int height, int tolerance, bool key)
{
    if (key)
    {
        reference = rgb;
        displayed = indices;
        return;
    }

    for (unsigned int y = 0; y < height; y += 4)
        for (unsigned int x = 0; x < width; x += 4)
        {
            int squared = 0, maximum = 0;
            bool changed = false;
            for (unsigned int row = 0; row < 4; ++row)
            {
                const unsigned int pixel = (y + row) * width + x;
                changed |= !std::equal(indices.begin() + pixel, indices.begin() + pixel + 4,
                                       displayed.begin() + pixel);
                for (unsigned int c = 3 * pixel; c < 3 * pixel + 12; ++c)
                {
                    const int delta = std::abs(int(rgb[c]) - int(reference[c]));
                    squared += delta * delta;
                    maximum = std::max(maximum, delta);
                }
            }
            // An unchanged tile keeps its last emitted RGB reference.
            if (!changed)
                continue;
            const bool hold = squared <= 48 * tolerance * tolerance && maximum <= 3 * tolerance;
            for (unsigned int row = 0; row < 4; ++row)
            {
                const unsigned int pixel = (y + row) * width + x;
                if (hold)
                    std::copy_n(displayed.begin() + pixel, 4, indices.begin() + pixel);
                else
                {
                    std::copy_n(indices.begin() + pixel, 4, displayed.begin() + pixel);
                    std::copy_n(rgb.begin() + 3 * pixel, 12, reference.begin() + 3 * pixel);
                }
            }
        }
}

static int WriteNativeFrames(unsigned int scale, unsigned int fps = 1, int tolerance = 0,
                             const char* palettePath = 0, const char* tablePath = 0)
{
    const unsigned int width = 320, height = 240;
    PaletteRgb palette[256];
    for (unsigned int i = 0; i < 256; ++i)
    {
        palette[i].red = KStockPaletteRgb[3 * i];
        palette[i].green = KStockPaletteRgb[3 * i + 1];
        palette[i].blue = KStockPaletteRgb[3 * i + 2];
    }
    PaletteByte codes[4096];
    if (palettePath)
    {
        PaletteRgb clip[256];
        if (!ReadExact(palettePath, reinterpret_cast<char*>(clip), sizeof(clip)))
            return 3;
        std::ofstream table(tablePath, std::ios::binary);
        for (unsigned int i = 0; i < 256; ++i)
        {
            const PalettePattern p = MatchPalette(palette, clip[i].red, clip[i].green, clip[i].blue);
            table.put(BayerPixel(p, PaletteNearest, 0, 0));
            for (unsigned int y = 0; y < 2; ++y)
                for (unsigned int x = 0; x < 2; ++x)
                    table.put(BayerPixel(p, PaletteBayer2, x, y));
        }
        table.close();
        if (!table)
            return 3;
        for (unsigned int key = 0; key < 4096; ++key)
        {
            const int red = ((key >> 8) & 15) * 16 + 8;
            const int green = ((key >> 4) & 15) * 16 + 8;
            const int blue = (key & 15) * 16 + 8;
            int best = 1000000;
            for (unsigned int i = 0; i < 256; ++i)
            {
                const int dr = red - clip[i].red, dg = green - clip[i].green, db = blue - clip[i].blue;
                const int error = 2 * dr * dr + 4 * dg * dg + db * db;
                if (error < best)
                {
                    best = error;
                    codes[key] = i;
                }
            }
        }
    }
    std::vector<PaletteByte> rgb(width * height * 3);
    std::vector<PaletteByte> indices(width * height * scale * scale);
    std::vector<PaletteByte> reference(tolerance ? rgb.size() : 0);
    std::vector<PaletteByte> displayed(tolerance ? indices.size() : 0);
    std::vector<PalettePattern> patterns(4096);
    PaletteRenderer renderer(palette, 0, 4, patterns.data());
    renderer.PrimeMatches(KStockPaletteMatches);
    renderer.Bind(indices.data(), width * scale, height * scale, width * scale,
                  scale, PaletteBayer4);
    unsigned int frame = 0;
    while (std::cin.read(reinterpret_cast<char*>(rgb.data()), rgb.size()))
    {
        if (palettePath)
            for (unsigned int i = 0; i < width * height; ++i)
                indices[i] = codes[((rgb[3 * i] & 240) << 4) |
                                   (rgb[3 * i + 1] & 240) | (rgb[3 * i + 2] >> 4)];
        else
            renderer.Render(rgb.data(), width, height, width * 3);
        if (tolerance)
            HoldTiles(rgb, indices, reference, displayed, width, height, tolerance, frame % fps == 0);
        std::cout.write(reinterpret_cast<const char*>(indices.data()), indices.size());
        ++frame;
    }
    return std::cin.eof() && std::cin.gcount() == 0 && std::cout ? 0 : 1;
}

static bool WriteStockPatterns(const char* path)
{
    PaletteRgb palette[256];
    if (!ReadExact(path, reinterpret_cast<char*>(palette), sizeof(palette)))
        return false;
    std::cout << "// Generated by benchmark/palette_reference from the R5 SDK palette.\n"
                 "#ifndef CINEMA_EPOC_STOCK_PALETTE_H\n#define CINEMA_EPOC_STOCK_PALETTE_H\n\n"
                 "namespace cinema\n{\nstatic const unsigned char KStockPaletteRgb[] = {\n";
    for (unsigned int i = 0; i < 256; ++i)
    {
        if (i % 8 == 0)
            std::cout << "    ";
        std::cout << static_cast<int>(palette[i].red) << ',' << static_cast<int>(palette[i].green)
                  << ',' << static_cast<int>(palette[i].blue) << ',';
        std::cout << (i % 8 == 7 ? '\n' : ' ');
    }
    std::cout << "};\n\nstatic const unsigned char KStockPaletteMatches[] = {\n";
    for (unsigned int i = 0; i < 4096; ++i)
    {
        if (i % 8 == 0)
            std::cout << "    ";
        const PalettePattern pattern = MatchPalette(palette, ((i >> 8) & 15) * 16 + 8,
                                                    ((i >> 4) & 15) * 16 + 8, (i & 15) * 16 + 8);
        std::cout << static_cast<int>(pattern.first) << ',' << static_cast<int>(pattern.second)
                  << ',' << static_cast<int>(pattern.coverage) << ',';
        std::cout << (i % 8 == 7 ? '\n' : ' ');
    }
    std::cout << "};\n}\n#endif\n";
    return static_cast<bool>(std::cout);
}

int main(int argc, char** argv)
{
    if (argc == 3 && std::string(argv[1]) == "--indices")
    {
        const std::string scale(argv[2]);
        if (scale == "1" || scale == "2")
            return WriteNativeFrames(scale == "1" ? 1 : 2);
        return 2;
    }
    const bool displayPatterns = argc == 6 && std::string(argv[1]) == "--patterns";
    if (displayPatterns || (argc == 5 && std::string(argv[1]) == "--indices" && std::string(argv[2]) == "1"))
    {
        const char* rate = argv[displayPatterns ? 4 : 3];
        const char* hold = argv[displayPatterns ? 5 : 4];
        char* rateEnd;
        char* toleranceEnd;
        const long fps = std::strtol(rate, &rateEnd, 10);
        const long tolerance = std::strtol(hold, &toleranceEnd, 10);
        if (*rateEnd || *toleranceEnd || rateEnd == rate || fps < 1 || fps > 25 ||
            toleranceEnd == hold || tolerance < 0 || tolerance > 12)
            return 2;
        return WriteNativeFrames(1, fps, tolerance, displayPatterns ? argv[2] : 0, displayPatterns ? argv[3] : 0);
    }
    if (argc == 2)
        return WriteStockPatterns(argv[1]) ? 0 : 3;
    if (argc != 7)
    {
        std::cerr << "usage: palette_reference palette.rgb input.rgb MODE SCALE BITS EXPANDED\n"
                  << "       palette_reference --indices SCALE < input.rgb > output.idx\n"
                  << "       palette_reference --indices 1 FPS TILE_HOLD < input.rgb > output.idx\n";
        return 2;
    }
    const int mode = std::atoi(argv[3]), scale = std::atoi(argv[4]),
              bits = std::atoi(argv[5]), expanded = std::atoi(argv[6]);
    if (mode < 0 || mode > 3 || (scale != 1 && scale != 2) ||
        (bits != 4 && bits != 5) || (expanded != 0 && expanded != 1))
        return 2;

    PaletteRgb palette[256];
    const unsigned int sourceWidth = 320, sourceHeight = 240;
    std::vector<PaletteByte> rgb(sourceWidth * sourceHeight * 3);
    if (!ReadExact(argv[1], reinterpret_cast<char*>(palette), sizeof(palette)) ||
        !ReadExact(argv[2], reinterpret_cast<char*>(rgb.data()), rgb.size()))
        return 3;

    const unsigned int width = sourceWidth * scale, height = sourceHeight * scale;
    const unsigned int entries = 1U << (3 * bits);
    std::vector<PalettePattern> patterns(entries);
    std::vector<PaletteByte> tiles(expanded ? 16UL * entries : 0), valid(expanded ? entries : 0);
    std::vector<PaletteByte> pixels(width * height);
    PaletteRenderer renderer(palette, 0, bits, patterns.data(),
                             expanded ? tiles.data() : 0, expanded ? valid.data() : 0);
    renderer.Bind(pixels.data(), width, height, width, scale, static_cast<PaletteMode>(mode));
    typedef std::chrono::steady_clock Clock;
    const Clock::time_point start = Clock::now();
    renderer.Render(rgb.data(), sourceWidth, sourceHeight, sourceWidth * 3);
    const Clock::time_point warm = Clock::now();
    for (unsigned int i = 0; i < 10; ++i)
        renderer.Render(rgb.data(), sourceWidth, sourceHeight, sourceWidth * 3);
    const Clock::time_point end = Clock::now();
    std::cerr << "cache_bytes=" << patterns.size() * sizeof(PalettePattern) + tiles.size() + valid.size()
              << " initial_ms=" << std::chrono::duration<double, std::milli>(warm - start).count()
              << " warm_ms=" << std::chrono::duration<double, std::milli>(end - warm).count() / 10 << '\n';
    std::cout << "P6\n" << width << ' ' << height << "\n255\n";
    for (std::size_t i = 0; i < pixels.size(); ++i)
        std::cout.write(reinterpret_cast<const char*>(palette + pixels[i]), sizeof(PaletteRgb));
    return std::cout ? 0 : 4;
}
