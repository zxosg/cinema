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
#endif
