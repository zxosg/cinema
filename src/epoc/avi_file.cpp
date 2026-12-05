#include "avi_file.h"

namespace cinema
{
AviFileSource::AviFileSource(RFile& aFile) : iFile(aFile), iSize(0), iCacheStart(0)
{
}

void AviFileSource::SetSize(TInt aSize)
{
    iSize = aSize >= 0 ? aSize : 0;
    iCache.Zero();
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
        if (iFile.Read(iCacheStart, iCache, amount) != KErrNone || iCache.Length() != amount)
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
    if (!aCount)
        return KErrNone;
    TPtr8 buffer(aData, 0, aCount);
    const TInt error = iFile.Read(aOffset, buffer, aCount);
    if (error != KErrNone)
        return error;
    return buffer.Length() == static_cast<TInt>(aCount) ? KErrNone : KErrCorrupt;
}
}
