#include <apaflrec.h>
#include <apacmdln.h>
#include <f32file.h>

namespace
{
const TUid KCinemaUid = {0x0F9C2B74};

class CCinemaRecognizer : public CApaFileRecognizerType
{
private:
    TRecognizedType DoRecognizeFileL(RFs&, TUidType)
    {
        if (TParsePtrC(*iFullFileName).Ext().CompareF(_L(".avi")) != 0)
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
