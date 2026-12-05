#include <eikapp.h>
#include <eikappui.h>
#include <eikcfdlg.h>
#include <eikcmds.hrh>
#include <eikdoc.h>
#include <eikenv.h>
#include <eikmenub.h>
#include <eikcmbut.h>
#include <eiklabel.h>
#include "avi.h"
#include "view_options.h"
#include "trace.h"
#include <eikon.rsg>
#include "cinema.rsg"

#include "cinema.hrh"

namespace
{
const TUid KCinemaUid = {0x0F9C2B74};
_LIT(KWorker, "CinemaPlayer.exe");
_LIT(KAviExtension, ".avi");

// The GUI only inspects headers. Keep its file adapter stack-sized and
// leave caching to the playback worker.
class THeaderSource : public cinema::AviSource
{
public:
    THeaderSource(RFile& aFile, TInt aSize) : iFile(aFile), iSize(aSize) {}
    cinema::AviOffset Size() const { return iSize; }

    bool Read(cinema::AviOffset aOffset, cinema::AviByte* aBytes, unsigned int aCount)
    {
        if (aOffset > iSize || aCount > iSize - aOffset)
            return false;
        TPtr8 destination(aBytes, 0, aCount);
        return iFile.Read(aOffset, destination, aCount) == KErrNone &&
            destination.Length() == static_cast<TInt>(aCount);
    }

private:
    RFile& iFile;
    cinema::AviOffset iSize;
};

class CPlayerProcess : public CActive
{
public:
    CPlayerProcess(CEikonEnv& aEnv, RFile& aTrace, CCoeControl& aView)
        : CActive(EPriorityStandard), iEnv(aEnv), iProcess(), iTrace(aTrace), iView(aView)
    {
        CActiveScheduler::Add(this);
    }

    ~CPlayerProcess() { Stop(); }

    void StartL(const TDesC& aInput)
    {
        if (IsActive())
            User::Leave(KErrInUse);
        TFileName image;
        Trace(iTrace, _L8("resolve_worker"));
        Dll::FileName(image);
        TParse path;
        User::LeaveIfError(path.Set(KWorker, &image, 0));
        Trace(iTrace, _L8("create_worker"));
        User::LeaveIfError(iProcess.Create(path.FullName(), aInput));
        iProcess.Logon(iStatus);
        SetActive();
        iProcess.Resume();
        Trace(iTrace, _L8("worker_resumed"));
    }

    TBool Running() const
    {
        return iProcess.Handle() && iProcess.ExitType() == EExitPending;
    }

    void Stop()
    {
        Cancel();
        if (iProcess.Handle())
        {
            if (iProcess.ExitType() == EExitPending)
            {
                TRequestStatus exited;
                iProcess.Logon(exited);
                iProcess.Kill(KErrCancel);
                User::WaitForRequest(exited);
            }
            iProcess.Close();
            iView.DrawNow();
            iEnv.WsSession().Flush();
            Trace(iTrace, _L8("ui_redrawn"));
        }
    }

private:
    void RunL()
    {
        const TInt result = iStatus.Int();
        const TExitType exit = iProcess.ExitType();
        Trace(iTrace, _L8("worker_exit_type"), exit);
        Trace(iTrace, _L8("worker_status"), result);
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
    RFile& iTrace;
    CCoeControl& iView;
};

class CCinemaView : public CCoeControl, public MCoeControlObserver
{
public:
    explicit CCinemaView(CEikAppUi& aUi)
        : iUi(aUi), iSmallFont(0), iTitleFont(0), iVolume(100)
    {
        for (TInt i = 0; i < 7; ++i)
            iButtons[i] = 0;
    }
    ~CCinemaView()
    {
        for (TInt i = 0; i < 7; ++i)
            delete iButtons[i];
        if (iTitleFont)
            iCoeEnv->ReleaseScreenFont(iTitleFont);
        if (iSmallFont)
            iCoeEnv->ReleaseScreenFont(iSmallFont);
    }

    void ConstructL(const TRect& aRect)
    {
        CreateWindowL();
        TFontSpec small(_L("Arial"), 6 * 20);
        iSmallFont = iCoeEnv->CreateScreenFontL(small);
        TFontSpec title(_L("Arial"), 8 * 20);
        title.iFontStyle.SetStrokeWeight(EStrokeWeightBold);
        iTitleFont = iCoeEnv->CreateScreenFontL(title);
        SetRectL(TRect(aRect.iTl, TSize(cinema::KControlPanelWidth, GridY(91))));
        const TPtrC labels[] = { _L("Open"), _L("Play/Pause"), _L("Stop"), _L("Zoom"),
                                _L("Vol -"), _L("Vol +"), _L("Mute") };
        for (TInt i = 0; i < 7; ++i)
        {
            iButtons[i] = new(ELeave) CEikCommandButton;
            iButtons[i]->SetContainerWindowL(*this);
            iButtons[i]->SetObserver(this);
            iButtons[i]->SetNonFocusing();
            iButtons[i]->SetBehavior(EEikButtonStaysClear);
            iButtons[i]->SetTextL(labels[i]);
            iButtons[i]->Label()->SetFont(iSmallFont);
            const TInt column = 2 + 62 * (i % 4);
            const TInt row = 52 + 19 * (i / 4);
            iButtons[i]->SetRectL(GridRect(column, row, column + 60, row + 18));
            iButtons[i]->ActivateL();
        }
        ActivateL();
    }

    void SetVolume(TInt aVolume)
    {
        iVolume = aVolume;
        DrawDeferred();
    }

    void SetClip(const TDesC& aName, const cinema::AviFormat& aFormat, RFile& aTrace)
    {
        Trace(aTrace, _L8("metadata_filename_length"), aName.Length());
        const TInt length = aName.Length() < iName.MaxLength() ? aName.Length() : iName.MaxLength();
        iName.Copy(TPtrC(aName.Ptr(), length));
        Trace(aTrace, _L8("metadata_filename_set"));
        iDetails.Zero();
        iDetails.AppendNum(static_cast<TUint>(aFormat.width));
        iDetails.Append(_L(" x "));
        iDetails.AppendNum(static_cast<TUint>(aFormat.height));
        iDetails.Append(_L("  |  Cinepak  |  "));
        iDetails.AppendNum(static_cast<TUint>(aFormat.videoRate));
        if (aFormat.videoScale != 1)
        {
            iDetails.Append('/');
            iDetails.AppendNum(static_cast<TUint>(aFormat.videoScale));
        }
        iDetails.Append(_L(" fps"));
        iSound.Zero();
        iSound.AppendNum(static_cast<TUint>(aFormat.audioBits));
        iSound.Append(_L("-bit PCM  |  8 kHz mono"));
        Trace(aTrace, _L8("metadata_text_set"));
        DrawDeferred();
    }

private:
    TInt CountComponentControls() const { return 7; }
    CCoeControl* ComponentControl(TInt aIndex) const { return iButtons[aIndex]; }

    void HandleControlEventL(CCoeControl* aControl, TCoeEvent aEvent)
    {
        if (aEvent != EEventStateChanged)
            return;
        const TInt commands[] = { ECinemaOpen, ECinemaPlay, ECinemaStop, ECinemaCycleZoom,
                                  ECinemaVolumeDown, ECinemaVolumeUp, ECinemaMute };
        for (TInt i = 0; i < 7; ++i)
            if (iButtons[i] == aControl)
                iUi.HandleCommandL(commands[i]);
    }

    TInt GridY(TInt aY) const
    {
        const TInt extra = Max(0, iSmallFont->HeightInPixels() - 10);
        return aY + (aY < 15 ? extra * aY / 15 : extra + extra * (aY - 15) / 12);
    }

    TRect GridRect(TInt aLeft, TInt aTop, TInt aRight, TInt aBottom) const
    {
        return TRect(aLeft, GridY(aTop), aRight, GridY(aBottom));
    }

    void DrawRow(CWindowGc& aGc, const TDesC& aText, TInt aTop) const
    {
        const TInt baseline = iSmallFont->AscentInPixels() +
            Max(0, (GridY(aTop + 12) - GridY(aTop) - iSmallFont->HeightInPixels()) / 2);
        aGc.DrawText(aText, GridRect(5, aTop, cinema::KControlPanelWidth - 4, aTop + 12),
                     baseline, CGraphicsContext::ELeft, 0);
    }

    void Draw(const TRect&) const
    {
        CWindowGc& gc = SystemGc();
        gc.SetBrushColor(TRgb(255, 255, 255));
        gc.Clear();
        gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
        gc.SetBrushColor(TRgb(187, 220, 247));
        gc.DrawRect(GridRect(0, 0, cinema::KControlPanelWidth, 15));
        gc.SetBrushStyle(CGraphicsContext::ENullBrush);
        gc.UseFont(iTitleFont);
        gc.DrawText(_L("Cinema"), TPoint(4, iTitleFont->AscentInPixels() + 1));
        gc.DiscardFont();

        gc.UseFont(iSmallFont);
        TBuf<20> volume;
        volume.Format(_L("Volume %d%%"), iVolume);
        gc.DrawText(volume, GridRect(110, 0, cinema::KControlPanelWidth - 4, 15),
                    iSmallFont->AscentInPixels() + 2, CGraphicsContext::ERight, 0);
        if (iName.Length())
        {
            DrawRow(gc, iName, 15);
            DrawRow(gc, iDetails, 27);
            DrawRow(gc, iSound, 39);
        }
        else
            DrawRow(gc, _L("Open a Cinepak AVI"), 15);
        gc.DiscardFont();
    }

    CEikAppUi& iUi;
    CEikCommandButton* iButtons[7];
    CFont* iSmallFont;
    CFont* iTitleFont;
    TInt iVolume;
    TBuf<96> iName, iDetails, iSound;
};

class CCinemaUi : public CEikAppUi
{
public:
    void ConstructL()
    {
        BaseConstructL();
        iTrace.Replace(iEikonEnv->FsSession(), _L("C:\\CinemaUi.txt"), EFileWrite);
        Trace(iTrace, _L8("ui_version"), 302);
        User::LeaveIfError(iOptions.CreateGlobal(cinema::KViewOptions, 4096, 4096));
        Options().iZoom = cinema::EHalf;
        Options().iVolume = 100;
        Options().iPauseRequested = EFalse;
        Options().iBlackBorders = EFalse;
        iUnmutedVolume = 100;
        Options().iForegroundGroup = iEikonEnv->RootWin().Identifier();
        Options().iVisibilityRequest = 0;
        Options().iVisibilityApplied = 0;
        iView = new(ELeave) CCinemaView(*this);
        iView->ConstructL(ClientRect());
        iProcess = new(ELeave) CPlayerProcess(*iEikonEnv, iTrace, *iView);
        iMenuResume = CPeriodic::NewL(CActive::EPriorityLow);
    }

    ~CCinemaUi()
    {
        delete iMenuResume;
        delete iProcess;
        delete iView;
        iOptions.Close();
        iTrace.Close();
    }

private:
    cinema::TViewOptions& Options() { return *reinterpret_cast<cinema::TViewOptions*>(iOptions.Base()); }

    void HandleCommandL(TInt aCommand)
    {
        switch (aCommand)
        {
        case ECinemaOpen: OpenL(); break;
        case ECinemaPlay:
            if (iProcess->IsActive())
            {
                Options().iPauseRequested = !Options().iPauseRequested;
                Trace(iTrace, _L8("pause_requested"), Options().iPauseRequested);
            }
            else if (iInput.Length())
                Start();
            break;
        case ECinemaStop:
            StopPlayback();
            break;
        case ECinemaHalf: SetZoom(cinema::EHalf); break;
        case ECinemaNative: SetZoom(cinema::ENative); break;
        case ECinemaDouble: SetZoom(cinema::EDouble); break;
        case ECinemaFull: SetZoom(cinema::EFull); break;
        case ECinemaFastFull: SetZoom(cinema::EFastFull); break;
        case ECinemaBlackBorders:
            Options().iBlackBorders = !Options().iBlackBorders;
            Trace(iTrace, _L8("black_borders"), Options().iBlackBorders);
            break;
        case ECinemaCycleZoom: SetZoom((Options().iZoom + 1) % 4); break;
        case ECinemaVolumeDown: SetVolume(Options().iVolume - 10); break;
        case ECinemaVolumeUp: SetVolume(Options().iVolume + 10); break;
        case ECinemaMute: SetVolume(Options().iVolume ? 0 : iUnmutedVolume); break;
        case EEikCmdExit: Exit(); break;
        }
    }

    TUint RequestVisibility(TBool aVisible)
    {
        const TUint request = Options().iVisibilityRequest;
        if (static_cast<TBool>(request & 1) != aVisible)
            return request;
        Options().iVisibilityRequest = request + 1;
        return request + 1;
    }

    void HideVideoForUiL()
    {
        if (!iProcess || !iProcess->IsActive())
            return;
        const TUint request = RequestVisibility(EFalse);
        if (Options().iVisibilityApplied == request)
            return;
        if (Options().iZoom == cinema::EFastFull)
            Options().iZoom = cinema::EHalf;
        for (TInt attempt = 0; Options().iVisibilityApplied != request && attempt < 30; ++attempt)
        {
            if (!iProcess->Running())
                break;
            User::After(10000);
        }
        const TBool acknowledged = Options().iVisibilityApplied == request || !iProcess->Running();
        Trace(iTrace, _L8("video_hidden"), acknowledged);
        if (!acknowledged)
            User::Leave(KErrTimedOut);
        iView->DrawNow();
        iEikonEnv->WsSession().Flush();
    }

    void StopPlayback()
    {
        iMenuResume->Cancel();
        TRAPD(result, HideVideoForUiL());
        Trace(iTrace, _L8("stop_handoff_status"), result);
        iProcess->Stop();
        iEikonEnv->InfoMsg(_L("Playback stopped"));
    }

    void WatchMenuClose()
    {
        if (iProcess && iProcess->Running() && (Options().iVisibilityRequest & 1) &&
            !iMenuResume->IsActive())
            iMenuResume->Start(100000, 100000, TCallBack(CheckMenuClosed, this));
    }

    static TInt CheckMenuClosed(TAny* aContext)
    {
        return static_cast<CCinemaUi*>(aContext)->ResumeWhenMenuCloses();
    }

    TInt ResumeWhenMenuCloses()
    {
        if (!iProcess->Running())
        {
            iMenuResume->Cancel();
            return 0;
        }

        CEikMenuBar* bar = MenuBar();
        if ((bar && bar->IsVisible()) ||
            iEikonEnv->WsSession().GetFocusWindowGroup() != Options().iForegroundGroup)
            return 1;

        RequestVisibility(ETrue);
        Trace(iTrace, _L8("video_resumed_after_menu"));
        iMenuResume->Cancel();
        return 0;
    }

    void DynInitMenuBarL(TInt aResourceId, CEikMenuBar* aMenuBar)
    {
        HideVideoForUiL();
        CEikAppUi::DynInitMenuBarL(aResourceId, aMenuBar);
        WatchMenuClose();
    }

    void DynInitMenuPaneL(TInt aResourceId, CEikMenuPane* aMenuPane)
    {
        HideVideoForUiL();
        CEikAppUi::DynInitMenuPaneL(aResourceId, aMenuPane);
        if (aResourceId == R_CINEMA_ZOOM)
            aMenuPane->SetItemTextL(ECinemaBlackBorders,
                Options().iBlackBorders ? _L("Black borders: On") : _L("Black borders: Off"));
        WatchMenuClose();
    }

    void SetZoom(TInt aMode)
    {
        Options().iZoom = aMode;
        if (!iMenuResume->IsActive())
            RequestVisibility(ETrue);
        Trace(iTrace, _L8("zoom_selected"), aMode);
        if (aMode != cinema::EFastFull)
        {
            const TPtrC labels[] = { _L("0.5:1"), _L("1:1"), _L("2:1"), _L("Full screen") };
            iEikonEnv->InfoMsg(labels[aMode]);
        }
    }

    void SetVolume(TInt aVolume)
    {
        if (aVolume < 0) aVolume = 0;
        if (aVolume > 100) aVolume = 100;
        Options().iVolume = aVolume;
        if (aVolume)
            iUnmutedVolume = aVolume;
        Trace(iTrace, _L8("volume_requested"), aVolume);
        iView->SetVolume(aVolume);
    }

    void OpenL()
    {
        if (iProcess->IsActive())
        {
            iEikonEnv->InfoMsg(_L("Stop the current video first"));
            return;
        }
        TFileName input(iLastFolder);
        if (!input.Length())
            input.Copy(_L("C:\\"));
        CEikFileOpenDialog* dialog = new(ELeave) CEikFileOpenDialog(&input);
        Trace(iTrace, _L8("file_picker"));
        if (dialog->ExecuteLD(R_EIK_DIALOG_FILE_OPEN))
        {
            Trace(iTrace, _L8("file_selected"));
            TRAPD(error, OpenFileL(input));
            Trace(iTrace, _L8("open_status"), error);
            if (error != KErrNone)
                iEikonEnv->HandleError(error);
        }
    }

    TBool ProcessCommandParametersL(TApaCommand aCommand, TFileName& aPath, const TDesC8& aTail)
    {
        if (aCommand == EApaCommandOpen && aPath.Length())
        {
            OpenFileL(aPath);
            aPath.Zero(); // A raw AVI is not an EIKON document store.
            return EFalse;
        }
        return CEikAppUi::ProcessCommandParametersL(aCommand, aPath, aTail);
    }

    void OpenFileL(const TDesC& aPath)
    {
        TParsePtrC selected(aPath);
        if (selected.Ext().CompareF(KAviExtension) != 0)
        {
            iEikonEnv->InfoMsg(_L("Choose an AVI file"));
            return;
        }
        Trace(iTrace, _L8("open_input"));
        RFile file;
        User::LeaveIfError(file.Open(iEikonEnv->FsSession(), aPath, EFileRead | EFileShareReadersOnly));
        CleanupClosePushL(file);
        TInt length;
        User::LeaveIfError(file.Size(length));
        if (length < 0)
            User::Leave(KErrCorrupt);
        THeaderSource source(file, length);
        cinema::AviReader reader;
        Trace(iTrace, _L8("inspect_input"));
        const cinema::AviResult result = reader.Open(source);
        Trace(iTrace, _L8("inspect_result"), result);
        Trace(iTrace, _L8("close_input"));
        CleanupStack::PopAndDestroy(); // file
        Trace(iTrace, _L8("input_closed"));
        if (result != cinema::AviOk)
        {
            iEikonEnv->InfoMsg(_L("Choose a Cinepak AVI with 8 kHz mono PCM"));
            return;
        }
        if (iProcess->IsActive())
            iProcess->Stop();
        Trace(iTrace, _L8("store_input_path"));
        iInput.Copy(aPath);
        iLastFolder.Copy(selected.DriveAndPath());
        Trace(iTrace, _L8("display_metadata"));
        iView->SetClip(selected.NameAndExt(), reader.Format(), iTrace);
        Trace(iTrace, _L8("metadata_ready"));
        Start();
    }

    void Start()
    {
        iMenuResume->Cancel();
        Options().iPauseRequested = EFalse;
        Options().iVisibilityRequest = 0;
        Options().iVisibilityApplied = 0;
        if (Options().iZoom == cinema::EFastFull)
            Options().iZoom = cinema::EHalf;
        TRAPD(error, iProcess->StartL(iInput));
        Trace(iTrace, _L8("start_status"), error);
        if (error != KErrNone)
        {
            TBuf<64> message;
            message.Append(_L("Could not start playback. Error "));
            message.AppendNum(error);
            iEikonEnv->InfoMsg(message);
        }
    }

    CPlayerProcess* iProcess;
    CPeriodic* iMenuResume;
    TInt iUnmutedVolume;
    CCinemaView* iView;
    RChunk iOptions;
    RFile iTrace;
    TFileName iLastFolder, iInput;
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
