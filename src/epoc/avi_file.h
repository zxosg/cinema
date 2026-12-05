#ifndef CINEMA_EPOC_AVI_FILE_H
#define CINEMA_EPOC_AVI_FILE_H

#include <f32file.h>

#include "avi.h"

namespace cinema
{
// Cache small structural reads separately for each AVI reader. Payloads are
// read directly into caller-owned buffers at their file offsets.
class AviFileSource : public AviSource
{
public:
    explicit AviFileSource(RFile& aFile);
    void SetSize(TInt aSize);
    AviOffset Size() const { return iSize; }
    bool Read(AviOffset aOffset, AviByte* aData, unsigned int aCount);
    TInt ReadExact(AviOffset aOffset, TUint8* aData, TUint aCount);

private:
    RFile& iFile;
    TUint iSize;
    TUint iCacheStart;
    TBuf8<8192> iCache;
};
}

#endif
