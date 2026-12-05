#include <eikapp.h>
#include <eikappui.h>
#include <eikcfdlg.h>
#include <eikcmds.hrh>
#include <eikdoc.h>
#include <eikenv.h>
#include <eikon.rsg>

#include "cinema.hrh"

namespace
{
const TUid KCinemaUid = {0x0F9C2B74};
_LIT(KWorker, "CinemaPlayer.exe");
_LIT(KAviExtension, ".avi");

class CPlayerProcess : public CActive
{
public:
    explicit CPlayerProcess(CEikonEnv& aEnv)
        : CActive(EPriorityStandard), iEnv(aEnv)
    {
        CActiveScheduler::Add(this);
    }

    ~CPlayerProcess() { Stop(); }

    void StartL(const TDesC& aInput)
    {
        if (IsActive())
            User::Leave(KErrInUse);
        TFileName image;
        Dll::FileName(image);
        TParse path;
        User::LeaveIfError(path.Set(KWorker, &image, 0));
        User::LeaveIfError(iProcess.Create(path.FullName(), aInput));
        iProcess.Logon(iStatus);
        SetActive();
        iProcess.Resume();
    }

    void Stop()
    {
        Cancel();
        if (iProcess.Handle())
        {
            if (iProcess.ExitType() == EExitPending)
                iProcess.Kill(KErrCancel);
            iProcess.Close();
        }
    }

private:
    void RunL()
    {
        const TInt result = iStatus.Int();
        const TExitType exit = iProcess.ExitType();
        Stop();
        if (exit == EExitPanic || result != KErrNone)
        {
            TBuf<64> message;
            message.Append(_L("Playback ended with error "));
            message.AppendNum(result);
            iEnv.InfoMsg(message);
        }
        else
            iEnv.InfoMsg(_L("Playback complete"));
    }

    void DoCancel() { iProcess.LogonCancel(iStatus); }

    CEikonEnv& iEnv;
    RProcess iProcess;
};

class CCinemaView : public CCoeControl
{
public:
    void ConstructL(const TRect& aRect)
    {
        CreateWindowL();
        SetRectL(aRect);
        ActivateL();
    }

private:
    void Draw(const TRect&) const
    {
        CWindowGc& gc = SystemGc();
        gc.Clear();
        const CFont* font = iCoeEnv->NormalFont();
        gc.UseFont(font);
        gc.DrawText(_L("Choose File > Open AVI to play a video."),
                    TPoint(12, 12 + font->AscentInPixels()));
        gc.DiscardFont();
    }
};

class CCinemaUi : public CEikAppUi
{
public:
    void ConstructL()
    {
        BaseConstructL();
        iProcess = new(ELeave) CPlayerProcess(*iEikonEnv);
        iView = new(ELeave) CCinemaView;
        iView->ConstructL(ClientRect());
    }

    ~CCinemaUi()
    {
        delete iProcess;
        delete iView;
    }

private:
    void HandleCommandL(TInt aCommand)
    {
        switch (aCommand)
        {
        case ECinemaOpen:
            OpenL();
            break;
        case ECinemaStop:
            iProcess->Stop();
            iEikonEnv->InfoMsg(_L("Playback stopped"));
            break;
        case EEikCmdExit:
            Exit();
            break;
        }
    }

    void OpenL()
    {
        if (iProcess->IsActive())
        {
            iEikonEnv->InfoMsg(_L("Stop the current video first"));
            return;
        }
        // The R5 picker expects a drive-qualified starting path.
        TFileName input(iLastFolder);
        if (!input.Length())
            input.Copy(_L("C:\\"));
        CEikFileOpenDialog* dialog = new(ELeave) CEikFileOpenDialog(&input);
        if (dialog->ExecuteLD(R_EIK_DIALOG_FILE_OPEN))
        {
            TParsePtrC selected(input);
            iLastFolder.Copy(selected.DriveAndPath());
            if (selected.Ext().CompareF(KAviExtension) != 0)
            {
                iEikonEnv->InfoMsg(_L("Choose an AVI file"));
                return;
            }
            TRAPD(error, iProcess->StartL(input));
            if (error != KErrNone)
            {
                TBuf<64> message;
                message.Append(_L("Could not start playback. Error "));
                message.AppendNum(error);
                iEikonEnv->InfoMsg(message);
            }
        }
    }

    CPlayerProcess* iProcess;
    CCinemaView* iView;
    TFileName iLastFolder;
};

class CCinemaDocument : public CEikDocument
{
public:
    explicit CCinemaDocument(CEikApplication& aApp) : CEikDocument(aApp) {}
private:
    CEikAppUi* CreateAppUiL() { return new(ELeave) CCinemaUi; }
};

class CCinemaApplication : public CEikApplication
{
private:
    TUid AppDllUid() const { return KCinemaUid; }
    CApaDocument* CreateDocumentL() { return new(ELeave) CCinemaDocument(*this); }
};
}

extern "C" EXPORT_C CApaApplication* NewApplication()
{
    return new CCinemaApplication;
}

GLDEF_C TInt E32Dll(TDllReason)
{
    return KErrNone;
}
