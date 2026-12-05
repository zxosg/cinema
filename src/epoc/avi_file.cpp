#include "avi_file.h"

namespace cinema
{
AviFileSource::AviFileSource(RFile& aFile) : iFile(aFile), iSize(0), iCacheStart(0), iReadTicks(0),
      iReadCalls(0), iCachedPayloadBytes(0)
{
}

void AviFileSource::SetSize(TInt aSize)
{
    iSize = aSize >= 0 ? aSize : 0;
    iCache.Zero();
    iReadTicks = iReadCalls = iCachedPayloadBytes = 0;
}

bool AviFileSource::Read(AviOffset aOffset, AviByte* aData, unsigned int aCount)
{
    if (!aData || aOffset > iSize || aCount > iSize - aOffset)
        return false;
    if (!aCount)
        return true;
    if (aCount > static_cast<TUint>(iCache.MaxLength()))
        return ReadExact(aOffset, aData, aCount) == KErrNone;

    if (aOffset < iCacheStart ||
        aOffset - iCacheStart + aCount > static_cast<TUint>(iCache.Length()))
    {
        iCacheStart = aOffset;
        const TUint remaining = iSize - iCacheStart;
        const TUint capacity = iCache.MaxLength();
        const TInt amount = remaining < capacity ? remaining : capacity;
        if (ReadAt(iCacheStart, iCache, amount) != KErrNone)
        {
            iCache.Zero();
            return false;
        }
    }
    Mem::Copy(aData, iCache.Ptr() + (aOffset - iCacheStart), aCount);
    return true;
}

TInt AviFileSource::ReadExact(AviOffset aOffset, TUint8* aData, TUint aCount)
{
    if (!aData || aOffset > iSize || aCount > iSize - aOffset)
        return KErrArgument;
    if (aOffset >= iCacheStart)
    {
        const AviOffset relative = aOffset - iCacheStart;
        const TUint cached = iCache.Length();
        if (relative < cached)
        {
            const TUint available = cached - relative;
            const TUint take = aCount < available ? aCount : available;
            Mem::Copy(aData, iCache.Ptr() + relative, take);
            iCachedPayloadBytes += take;
            aCount -= take;
            aOffset += take;
            aData += take;
        }
    }
    if (!aCount)
        return KErrNone;
    TPtr8 buffer(aData, 0, aCount);
    return ReadAt(aOffset, buffer, aCount);
}

TInt AviFileSource::ReadAt(TUint aOffset, TDes8& aBuffer, TUint aCount)
{
    const TUint before = User::TickCount();
    ++iReadCalls;
    const TInt error = iFile.Read(aOffset, aBuffer, aCount);
    iReadTicks += User::TickCount() - before;
    if (error != KErrNone)
        return error;
    return aBuffer.Length() == static_cast<TInt>(aCount) ? KErrNone : KErrCorrupt;
}
}
