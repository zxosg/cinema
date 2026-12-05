#ifndef CINEMA_AVI_H
#define CINEMA_AVI_H

namespace cinema
{
// AVI 1.0 fields fit in 32 bits. File offsets use unsigned long, including
// on C++98 hosts where it is wider than 32 bits.
typedef unsigned long AviOffset;
typedef unsigned char AviByte;

class AviSource
{
public:
    virtual ~AviSource() {}
    virtual AviOffset Size() const = 0;
    // Return true only if all count bytes were copied.
    virtual bool Read(AviOffset offset, AviByte* data, unsigned int count) = 0;
};

enum AviResult { AviOk, AviEnd, AviInvalid, AviUnsupported, AviIoError };
enum AviKind { AviVideo, AviAudio };

struct AviFormat
{
    AviOffset width, height, videoRate, videoScale, videoStart, videoLength;
    AviOffset audioRate, audioBlockAlign, audioBits;
    AviOffset audioStreamRate, audioScale, audioStart;
};

struct AviPacket
{
    AviKind kind;
    AviOffset offset, size;
};

class AviReader
{
public:
    AviReader();
    AviResult Open(AviSource& source);
    const AviFormat& Format() const { return format_; }
    AviResult Next(AviPacket& packet);

private:
    struct Chunk
    {
        AviOffset id, body, size, end, next;
    };

    AviResult ReadChunk(AviOffset position, AviOffset limit, Chunk& chunk);
    AviResult ReadType(const Chunk& chunk, AviOffset& type);
    AviResult ReadHeaders(AviOffset position, AviOffset limit);
    AviResult ReadStream(AviOffset position, AviOffset limit, int index);

    AviSource* source_;
    AviFormat format_;
    int video_, audio_;
    enum { MaxRecordDepth = 8 };
    AviOffset position_, limits_[MaxRecordDepth + 1], resumes_[MaxRecordDepth];
    int depth_;
    AviResult state_;
};
}
#endif
