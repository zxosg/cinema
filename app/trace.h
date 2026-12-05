#ifndef CINEMA_TRACE_H
#define CINEMA_TRACE_H
#include <f32file.h>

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
