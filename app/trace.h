#ifndef CINEMA_TRACE_H
#define CINEMA_TRACE_H
#include <f32file.h>

inline void OpenTrace(RFs& aFs, RFile& aFile, const TDesC& aPath)
{
    TInt error = aFile.Open(aFs, aPath, EFileWrite);
    if (error == KErrNotFound)
        error = aFile.Create(aFs, aPath, EFileWrite);
    if (error == KErrNone)
    {
        TInt offset = 0;
        if (aFile.Seek(ESeekEnd, offset) != KErrNone)
            aFile.Close();
    }
}

inline void Trace(RFile& aFile, const TDesC8& aStage, TInt aCode = 0)
{
    if (!aFile.SubSessionHandle())
        return;
    TBuf8<80> line;
    line.Append(aStage);
    line.Append('=');
    line.AppendNum(aCode);
    line.Append(_L8("\r\n"));
    aFile.Write(line);
    aFile.Flush();
}

inline void TraceClipPath(RFile& aFile, const TDesC& aPath)
{
    TBuf8<6 * KMaxFileName + 32> line(_L8("clip_path="));
    const TUint8 hex[] = "0123456789ABCDEF";
    const TInt length = Min(aPath.Length(), KMaxFileName);
    for (TInt i = 0; i < length; ++i)
    {
        const TUint c = aPath[i];
        if (c == '\\')
            line.Append(_L8("\\\\"));
        else if (c >= 32 && c < 127)
            line.Append(c);
        else
        {
            line.Append(_L8("\\u"));
            for (TInt shift = 12; shift >= 0; shift -= 4)
                line.Append(hex[(c >> shift) & 15]);
        }
    }
    line.Append(_L8("\r\n"));
    aFile.Write(line);
    aFile.Flush();
}
#endif
