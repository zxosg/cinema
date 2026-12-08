#include "avi.h"

namespace cinema
{
namespace
{
AviOffset Le16(const AviByte* data)
{
    return static_cast<AviOffset>(data[0]) |
           (static_cast<AviOffset>(data[1]) << 8);
}

AviOffset Le32(const AviByte* data)
{
    return Le16(data) | (Le16(data + 2) << 16);
}

AviOffset FourCC(const char* tag)
{
    return static_cast<AviOffset>(tag[0]) |
           (static_cast<AviOffset>(tag[1]) << 8) |
           (static_cast<AviOffset>(tag[2]) << 16) |
           (static_cast<AviOffset>(tag[3]) << 24);
}
}

AviReader::AviReader()
    : source_(0), format_(), video_(-1), audio_(-1), paletteOffset_(0), paletteEntries_(0), position_(0),
      depth_(0), state_(AviInvalid)
{
}

AviResult AviReader::ReadChunk(AviOffset position, AviOffset limit, Chunk& chunk)
{
    AviByte data[8];
    if (position > limit || limit - position < sizeof(data))
        return AviInvalid;
    if (!source_->Read(position, data, sizeof(data)))
        return AviIoError;

    chunk.id = Le32(data);
    chunk.size = Le32(data + 4);
    chunk.body = position + sizeof(data);
    const AviOffset available = limit - chunk.body;
    if (chunk.size > available || (chunk.size == available && (chunk.size & 1)))
        return AviInvalid;
    chunk.end = chunk.body + chunk.size;
    chunk.next = chunk.end + (chunk.size & 1);
    return AviOk;
}

AviResult AviReader::ReadType(const Chunk& chunk, AviOffset& type)
{
    AviByte data[4];
    if (chunk.size < sizeof(data))
        return AviInvalid;
    if (!source_->Read(chunk.body, data, sizeof(data)))
        return AviIoError;
    type = Le32(data);
    return AviOk;
}

AviResult AviReader::Open(AviSource& source)
{
    source_ = &source;
    AviFormat empty = AviFormat();
    format_ = empty;
    video_ = audio_ = -1;
    paletteOffset_ = paletteEntries_ = 0;
    depth_ = 0;
    state_ = AviInvalid;
    Chunk root;
    const AviOffset length = source.Size();
    AviResult result = ReadChunk(0, length, root);
    if (result != AviOk)
        return result;
    if (root.id != FourCC("RIFF"))
        return AviUnsupported;
    AviOffset type;
    result = ReadType(root, type);
    if (result != AviOk)
        return result;
    if (type != FourCC("AVI ") || root.next != length)
        return AviUnsupported;

    bool headers = false;
    bool movies = false;
    for (AviOffset at = root.body + 4; at < root.end;)
    {
        Chunk chunk;
        result = ReadChunk(at, root.end, chunk);
        if (result != AviOk)
            return result;
        at = chunk.next;
        if (chunk.id != FourCC("LIST"))
            continue;
        result = ReadType(chunk, type);
        if (result != AviOk)
            return result;
        if (type == FourCC("hdrl"))
        {
            if (headers || movies)
                return AviInvalid;
            result = ReadHeaders(chunk.body + 4, chunk.end);
            if (result != AviOk)
                return result;
            headers = true;
        }
        else if (type == FourCC("movi"))
        {
            if (!headers || movies)
                return AviInvalid;
            position_ = chunk.body + 4;
            limits_[0] = chunk.end;
            movies = true;
        }
    }

    if (!headers || !movies)
        return AviInvalid;
    if (video_ < 0 || audio_ < 0)
        return AviUnsupported;
    state_ = AviOk;
    return AviOk;
}

AviResult AviReader::ReadHeaders(AviOffset position, AviOffset limit)
{
    bool mainHeader = false;
    int streams = 0;
    AviOffset declaredStreams = 0;
    while (position < limit)
    {
        Chunk chunk;
        AviResult result = ReadChunk(position, limit, chunk);
        if (result != AviOk)
            return result;
        position = chunk.next;
        if (chunk.id == FourCC("avih"))
        {
            AviByte data[56];
            if (mainHeader || chunk.size < sizeof(data))
                return AviInvalid;
            if (!source_->Read(chunk.body, data, sizeof(data)))
                return AviIoError;
            declaredStreams = Le32(data + 24);
            mainHeader = true;
        }
        else if (chunk.id == FourCC("LIST"))
        {
            AviOffset type;
            result = ReadType(chunk, type);
            if (result != AviOk)
                return result;
            if (type == FourCC("strl"))
            {
                if (streams == 100)
                    return AviUnsupported;
                result = ReadStream(chunk.body + 4, chunk.end, streams);
                if (result != AviOk)
                    return result;
                ++streams;
            }
        }
    }
    return mainHeader && declaredStreams == static_cast<AviOffset>(streams)
        ? AviOk : AviInvalid;
}

AviResult AviReader::ReadStream(AviOffset position, AviOffset limit, int index)
{
    Chunk header = Chunk();
    Chunk format = Chunk();
    while (position < limit)
    {
        Chunk chunk;
        AviResult result = ReadChunk(position, limit, chunk);
        if (result != AviOk)
            return result;
        position = chunk.next;
        if (chunk.id == FourCC("strh"))
        {
            if (header.body)
                return AviInvalid;
            header = chunk;
        }
        else if (chunk.id == FourCC("strf"))
        {
            if (format.body)
                return AviInvalid;
            format = chunk;
        }
    }

    // The fields used here end before the optional display rectangle.
    AviByte stream[48];
    if (header.size < sizeof(stream) || !format.body)
        return AviInvalid;
    if (!source_->Read(header.body, stream, sizeof(stream)))
        return AviIoError;
    const AviOffset type = Le32(stream);
    const AviOffset scale = Le32(stream + 20);
    const AviOffset streamRate = Le32(stream + 24);
    const AviOffset start = Le32(stream + 28);
    if (type == FourCC("vids"))
    {
        AviByte video[40];
        if (format.size < sizeof(video))
            return AviInvalid;
        if (!source_->Read(format.body, video, sizeof(video)))
            return AviIoError;
        const AviOffset headerSize = Le32(video);
        if (headerSize < sizeof(video) || headerSize > format.size)
            return AviInvalid;
        const AviOffset compression = Le32(video + 16) | 0x20202020UL;
        const bool cinepak = compression == FourCC("cvid");
        const bool video1 = compression == FourCC("cram") || compression == FourCC("msvc") ||
                            compression == FourCC("wham");
#ifdef CINEMA_SMC_PROBE
        const bool smc = compression == FourCC("smc ");
#else
        const bool smc = false;
#endif
#ifdef CINEMA_NATIVE_PROBE
#ifdef CINEMA_PNT4_PROBE
        const bool nativePacketCompression = compression == FourCC("pnt4");
#else
        const bool nativePacketCompression = false;
#endif
        const bool nativeFourColours = compression == FourCC("pnt3") || nativePacketCompression;
        const bool nativePatterns = compression == FourCC("pnt2") || nativeFourColours;
        const bool native = compression == FourCC("pnt1") || nativePatterns;
#else
        const bool nativePacketCompression = false;
        const bool nativeFourColours = false;
        const bool nativePatterns = false;
        const bool native = false;
#endif
        const unsigned int bits = Le16(video + 14);
        if (video_ >= 0 || (!cinepak && !video1 && !smc && !native) ||
            (video1 && bits != 8 && bits != 16) || ((smc || native) && bits != 8))
            return AviUnsupported;
        const AviOffset width = Le32(video + 4);
        const AviOffset height = Le32(video + 8);
        if (!width || !height || !scale || !streamRate || Le16(video + 12) != 1)
            return AviInvalid;
        if (width > 0xffffUL || height > 0xffffUL)
            return AviUnsupported;
        if ((video1 || smc || native) && ((width & 3) || (height & 3)))
            return AviUnsupported;
        if (nativePatterns)
        {
            if (format.size - headerSize != NativePatternBytes)
                return AviInvalid;
            paletteOffset_ = format.body + headerSize;
        }
        if ((video1 || smc) && bits == 8)
        {
            const AviOffset declared = Le32(video + 32);
            const AviOffset entries = declared ? declared : 256;
            if (entries > 256 || entries > (format.size - headerSize) / 4)
                return AviInvalid;
            paletteOffset_ = format.body + headerSize;
            paletteEntries_ = entries;
        }
        format_.codec = native ? AviNativeTile : smc ? AviSmc : video1 ? AviMsVideo1 : AviCinepak;
        format_.videoBits = bits;
        format_.nativePatterns = nativePatterns;
        format_.nativeFourColours = nativeFourColours;
        format_.nativePacketCompression = nativePacketCompression;
        format_.width = width;
        format_.height = height;
        format_.videoScale = scale;
        format_.videoRate = streamRate;
        format_.videoStart = start;
        format_.videoLength = Le32(stream + 32);
        video_ = index;
    }
    else if (type == FourCC("auds"))
    {
        AviByte audio[16];
        if (format.size < sizeof(audio))
            return AviInvalid;
        if (!source_->Read(format.body, audio, sizeof(audio)))
            return AviIoError;
        const AviOffset rate = Le32(audio + 4);
        const AviOffset bits = Le16(audio + 14);
        if (audio_ >= 0 || Le16(audio) != 1 || Le16(audio + 2) != 1 ||
            rate != 8000 || (bits != 8 && bits != 16))
            return AviUnsupported;
        const AviOffset align = Le16(audio + 12);
        if (!scale || !streamRate || align != bits / 8 || Le32(audio + 8) != rate * align)
            return AviInvalid;
        format_.audioRate = rate;
        format_.audioBits = bits;
        format_.audioBlockAlign = align;
        format_.audioStreamRate = streamRate;
        format_.audioScale = scale;
        format_.audioStart = start;
        audio_ = index;
    }
    return AviOk;
}

AviResult AviReader::ReadVideoPalette(PaletteRgb* colours)
{
    if (!colours || !paletteEntries_ || (state_ != AviOk && state_ != AviEnd))
        return AviInvalid;

    AviByte table[256 * 4];
    if (!source_->Read(paletteOffset_, table, paletteEntries_ * 4))
        return AviIoError;
    for (unsigned int i = 0; i < paletteEntries_; ++i)
    {
        colours[i].red = table[4 * i + 2];
        colours[i].green = table[4 * i + 1];
        colours[i].blue = table[4 * i];
    }
    const PaletteRgb black = PaletteRgb();
    for (unsigned int i = paletteEntries_; i < 256; ++i)
        colours[i] = black;
    return AviOk;
}

AviResult AviReader::ReadNativePatterns(AviByte* table)
{
    if (!table || !format_.nativePatterns || (state_ != AviOk && state_ != AviEnd))
        return AviInvalid;
    return source_->Read(paletteOffset_, table, NativePatternBytes) ? AviOk : AviIoError;
}

AviResult AviReader::Next(AviPacket& packet)
{
    while (state_ == AviOk)
    {
        if (position_ == limits_[depth_])
        {
            if (depth_ == 0)
                return state_ = AviEnd;
            position_ = resumes_[--depth_];
            continue;
        }

        Chunk chunk;
        const AviResult result = ReadChunk(position_, limits_[depth_], chunk);
        if (result != AviOk)
            return state_ = result;
        position_ = chunk.next;
        if (chunk.id == FourCC("LIST"))
        {
            AviOffset type;
            const AviResult typeResult = ReadType(chunk, type);
            if (typeResult != AviOk)
                return state_ = typeResult;
            if (type == FourCC("rec "))
            {
                if (depth_ == MaxRecordDepth)
                    return state_ = AviUnsupported;
                resumes_[depth_++] = position_;
                position_ = chunk.body + 4;
                limits_[depth_] = chunk.end;
            }
            continue;
        }

        const int first = static_cast<int>(chunk.id & 255) - '0';
        const int second = static_cast<int>((chunk.id >> 8) & 255) - '0';
        if (first < 0 || first > 9 || second < 0 || second > 9)
            continue;
        const int stream = 10 * first + second;
        const AviOffset suffix = chunk.id >> 16;
        if (stream == video_ && (suffix == (FourCC("dc  ") & 0xffffUL) ||
                                  suffix == (FourCC("db  ") & 0xffffUL)))
            packet.kind = AviVideo;
        else if (stream == video_ && format_.codec == AviMsVideo1 && format_.videoBits == 8 &&
                 suffix == (FourCC("pc  ") & 0xffffUL))
            packet.kind = AviPalette;
        else if (stream == audio_ && suffix == (FourCC("wb  ") & 0xffffUL))
        {
            if (chunk.size % format_.audioBlockAlign)
                return state_ = AviInvalid;
            packet.kind = AviAudio;
        }
        else
            continue;

        packet.offset = chunk.body;
        packet.size = chunk.size;
        return AviOk;
    }
    return state_;
}
}
