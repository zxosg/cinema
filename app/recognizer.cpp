#include <apaflrec.h>
#include <apacmdln.h>
#include "avi_file.h"

namespace
{
const TUid KCinemaUid = {0x0F9C2B74};

void DeleteSource(TAny* aSource)
{
    delete static_cast<cinema::AviFileSource*>(aSource);
}

class CCinemaRecognizer : public CApaFileRecognizerType
{
private:
    TRecognizedType DoRecognizeFileL(RFs& aFs, TUidType)
    {
        if (TParsePtrC(*iFullFileName).Ext().CompareF(_L(".avi")) != 0)
            return ENotRecognized;

        RFile file;
        if (file.Open(aFs, *iFullFileName, EFileRead | EFileShareReadersOnly) != KErrNone)
            return ENotRecognized;
        CleanupClosePushL(file);
        TInt bytes;
        User::LeaveIfError(file.Size(bytes));
        cinema::AviFileSource* source = new(ELeave) cinema::AviFileSource(file);
        CleanupStack::PushL(TCleanupItem(DeleteSource, source));
        source->SetSize(bytes);
        cinema::AviReader reader;
        const cinema::AviResult status = reader.Open(*source);
        const cinema::AviFormat& format = reader.Format();
        CleanupStack::PopAndDestroy(2); // source, file
        if (status != cinema::AviOk || format.width > 320 || format.height > 240 ||
            (format.width & 3) || (format.height & 3) ||
            format.videoStart || format.audioStart)
            return ENotRecognized;
        iAppUid = KCinemaUid;
        iRecognizedType = EDoc;
        return EDoc;
    }

    TThreadId RunL(TApaCommand, const TDesC*, const TDesC8*) const
    {
        TApaAppEntry app;
        User::LeaveIfError(iFileRecognizer->AppLocator()->GetAppEntryByUid(app, KCinemaUid));
        CApaCommandLine* command = CApaCommandLine::NewLC();
        command->SetLibraryNameL(app.iFullName);
        command->SetCommandL(EApaCommandOpen);
        command->SetDocumentNameL(*iFullFileName);
        const TThreadId id = AppRunL(*command);
        CleanupStack::PopAndDestroy();
        return id;
    }
};
}

extern "C" EXPORT_C CApaFileRecognizerType* CreateRecognizer()
{
    return new CCinemaRecognizer;
}

GLDEF_C TInt E32Dll(TDllReason)
{
    return KErrNone;
}
