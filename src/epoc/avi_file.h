#ifndef CINEMA_EPOC_AVI_FILE_H
#define CINEMA_EPOC_AVI_FILE_H

#include <f32file.h>

#include "avi.h"

namespace cinema
{
// Cache structural reads separately for each AVI reader. Payload reads
// reuse cached bytes and read the rest directly into caller-owned buffers.
class AviFileSource : public AviSource
{
public:
    explicit AviFileSource(RFile& aFile);
    void SetSize(TInt aSize);
    AviOffset Size() const { return iSize; }
    bool Read(AviOffset aOffset, AviByte* aData, unsigned int aCount);
    TInt ReadExact(AviOffset aOffset, TUint8* aData, TUint aCount);
    TUint ReadTicks() const { return iReadTicks; }
    TUint ReadCalls() const { return iReadCalls; }
    TUint CachedPayloadBytes() const { return iCachedPayloadBytes; }

private:
    TInt ReadAt(TUint aOffset, TDes8& aBuffer, TUint aCount);

    RFile& iFile;
    TUint iSize;
    TUint iCacheStart;
    TUint iReadTicks, iReadCalls, iCachedPayloadBytes;
    TBuf8<8192> iCache;
};
}

#endif
