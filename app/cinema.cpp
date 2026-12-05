#include <eikapp.h>
#include <eikappui.h>
#include <eikcfdlg.h>
#include <eikcmds.hrh>
#include <eikdoc.h>
#include <eikenv.h>
#include <eikmenub.h>
#include <eikcmbut.h>
#include <eiklabel.h>
#include <e32keys.h>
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
    CCinemaView(CEikAppUi& aUi, cinema::TViewOptions& aOptions)
        : iUi(aUi), iOptions(aOptions), iSmallFont(0), iTitleFont(0), iVolume(100),
          iZoom(cinema::EHalf), iState(0), iElapsed(0), iTotal(0), iDragRevision(0), iClipSize(320, 240),
          iDragging(EFalse), iVolumeDrag(EFalse)
    {
        for (TInt i = 0; i < 4; ++i)
            iButtons[i] = 0;
    }
    ~CCinemaView()
    {
        for (TInt i = 0; i < 4; ++i)
            delete iButtons[i];
        if (iTitleFont)
            iCoeEnv->ReleaseScreenFont(iTitleFont);
        if (iSmallFont)
            iCoeEnv->ReleaseScreenFont(iSmallFont);
    }

    void ConstructL(const TRect& aRect)
    {
        CreateWindowL();
        Window().PointerFilter(EPointerFilterDrag, 0);
        iWorkArea = aRect;
        TFontSpec small(_L("Arial"), 6 * 20);
        iSmallFont = iCoeEnv->CreateScreenFontL(small);
        TFontSpec title(_L("Arial"), 8 * 20);
        title.iFontStyle.SetStrokeWeight(EStrokeWeightBold);
        iTitleFont = iCoeEnv->CreateScreenFontL(title);
        SetRectL(TRect(aRect.iTl, TSize(cinema::KControlPanelWidth, GridY(94))));
        MovePanel(aRect.iTl + TPoint(8, 120));
        const TPtrC labels[] = { _L("Open"), _L("Play"), _L("Stop"), _L("Zoom") };
        for (TInt i = 0; i < 4; ++i)
        {
            iButtons[i] = new(ELeave) CEikCommandButton;
            iButtons[i]->SetContainerWindowL(*this);
            iButtons[i]->SetObserver(this);
            iButtons[i]->SetNonFocusing();
            iButtons[i]->SetBehavior(EEikButtonStaysClear);
            iButtons[i]->SetTextL(labels[i]);
            iButtons[i]->Label()->SetFont(iSmallFont);
            const TInt column = 4 + 79 * i;
            iButtons[i]->SetRectL(GridRect(column, 73, column + 75, 91));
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
        // R5 panics if Left() is asked for more than the source contains.
        const TInt length = Min(aName.Length(), iName.MaxLength());
        iName.Copy(TPtrC(aName.Ptr(), length));
        Trace(aTrace, _L8("metadata_filename_set"));
        iClipSize = TSize(aFormat.width, aFormat.height);
        iDetails.Zero();
        iDetails.AppendNum(static_cast<TUint>(aFormat.width));
        iDetails.Append(_L("x"));
        iDetails.AppendNum(static_cast<TUint>(aFormat.height));
        iDetails.Append(_L(" | Cinepak | "));
        iDetails.AppendNum(static_cast<TUint>(aFormat.videoRate));
        if (aFormat.videoScale != 1)
        {
            iDetails.Append('/');
            iDetails.AppendNum(static_cast<TUint>(aFormat.videoScale));
        }
        iDetails.Append(_L(" fps | PCM "));
        iDetails.AppendNum(static_cast<TUint>(aFormat.audioBits));
        iDetails.Append(_L("-bit | 8 kHz mono"));
        iTotal = 0;
        if (aFormat.videoLength <= 0xffffffffUL / aFormat.videoScale)
        {
            const cinema::AviOffset ticks = aFormat.videoLength * aFormat.videoScale;
            const cinema::AviOffset seconds = ticks / aFormat.videoRate + (ticks % aFormat.videoRate != 0);
            if (seconds <= KMaxTInt)
                iTotal = seconds;
        }
        iElapsed = 0;
        MovePanel(Position());
        Trace(aTrace, _L8("metadata_text_set"));
        DrawDeferred();
    }

    TUint TotalSeconds() const { return iTotal; }

    TBool CanZoom(TInt aZoom) const
    {
        if (aZoom < cinema::EHalf || aZoom > cinema::EDouble)
            return EFalse;
        const TSize canvas = CanvasSize(aZoom);
        return Max(Size().iWidth, canvas.iWidth) <= iWorkArea.Width() &&
            Size().iHeight + canvas.iHeight <= iWorkArea.Height();
    }

    void RefreshL(TBool aRunning)
    {
        const TUint drag = iOptions.iCanvasDragRevision;
        if (drag != iDragRevision)
        {
            const TUint anchor = iOptions.iCanvasDragAnchor;
            iDragRevision = drag;
            MovePanel(TPoint(anchor & 0xffff, anchor >> 16));
        }
        const TInt state = !aRunning ? 0 : (iOptions.iSeekRequest != iOptions.iSeekApplied ? 4 :
            (iOptions.iPaused ? 3 : (iOptions.iPauseRequested ? 2 : 1)));
        const TUint elapsed = iOptions.iPlayedSamples / 8000;
        if (state == iState && elapsed == iElapsed && iZoom == iOptions.iZoom)
            return;
        if (state != iState)
        {
            const TPtrC text = state == 0 ? _L("Play") : ((state == 1 || (state == 4 && !iOptions.iPauseRequested)) ? _L("Pause") : _L("Resume"));
            iButtons[1]->SetTextL(text);
            iButtons[1]->Label()->SetFont(iSmallFont);
            iButtons[1]->DrawDeferred();
        }
        const TBool zoomChanged = iZoom != iOptions.iZoom;
        iZoom = iOptions.iZoom;
        if (zoomChanged)
            MovePanel(Position());
        iState = state;
        iElapsed = elapsed;
        DrawDeferred();
    }

private:
    TInt CountComponentControls() const { return 4; }
    CCoeControl* ComponentControl(TInt aIndex) const { return iButtons[aIndex]; }

    void HandleControlEventL(CCoeControl* aControl, TCoeEvent aEvent)
    {
        if (aEvent != EEventStateChanged)
            return;
        const TInt commands[] = { ECinemaOpen, ECinemaPlay, ECinemaStop, ECinemaCycleZoom };
        for (TInt i = 0; i < 4; ++i)
            if (iButtons[i] == aControl)
                iUi.HandleCommandL(commands[i]);
    }

    TSize CanvasSize(TInt aZoom) const
    {
        if (aZoom == cinema::ENative)
            return iClipSize;
        if (aZoom == cinema::EDouble)
            return TSize(2 * iClipSize.iWidth, 2 * iClipSize.iHeight);
        return TSize(iClipSize.iWidth / 2, iClipSize.iHeight / 2);
    }

    void MovePanel(const TPoint& aTarget)
    {
        const TSize canvas = CanvasSize(iOptions.iZoom);
        const TInt right = iWorkArea.iBr.iX - Max(Size().iWidth, canvas.iWidth);
        const TInt bottom = iWorkArea.iBr.iY - Size().iHeight;
        const TInt top = Min(bottom, iWorkArea.iTl.iY + canvas.iHeight);
        const TPoint position(Max(iWorkArea.iTl.iX, Min(right, aTarget.iX)),
                             Max(top, Min(bottom, aTarget.iY)));
        if (position != Position())
            SetPosition(position);
        iOptions.iPanelAnchor = static_cast<TUint>(position.iX) |
            (static_cast<TUint>(position.iY) << 16);
    }

    void HandlePointerEventL(const TPointerEvent& aEvent)
    {
        const TRect meter = GridRect(61, 40, 260, 55);
        if (aEvent.iType == TPointerEvent::EButton1Down)
        {
            iDragging = GridRect(0, 0, cinema::KControlPanelWidth, 16).Contains(aEvent.iPosition);
            iVolumeDrag = meter.Contains(aEvent.iPosition);
            if (iDragging || iVolumeDrag)
            {
                iDragOffset = aEvent.iPosition;
                SetPointerCapture();
            }
        }
        if (iDragging || iVolumeDrag)
        {
            if (iDragging && aEvent.iType == TPointerEvent::EDrag)
                MovePanel(Position() + aEvent.iPosition - iDragOffset);
            if (iVolumeDrag && aEvent.iType != TPointerEvent::EButton1Up)
            {
                const TInt percent = Max(0, Min(100, 100 * (aEvent.iPosition.iX - meter.iTl.iX) /
                    (meter.Width() - 1)));
                if (percent != iVolume)
                    iUi.HandleCommandL(ECinemaVolumeBase + percent);
            }
            if (aEvent.iType == TPointerEvent::EButton1Up)
            {
                iDragging = iVolumeDrag = EFalse;
                SetPointerCapture(EFalse);
            }
            return;
        }
        CCoeControl::HandlePointerEventL(aEvent);
    }

    TKeyResponse OfferKeyEventL(const TKeyEvent& aKey, TEventCode aType)
    {
        if (aType != EEventKey)
            return EKeyWasNotConsumed;
        if (aKey.iModifiers & EModifierCtrl)
        {
            if (aKey.iCode != 13 && aKey.iCode != 'm' && aKey.iCode != 'M')
                return EKeyWasNotConsumed;
            iUi.HandleCommandL((aKey.iModifiers & EModifierShift) ? ECinemaZoomOut : ECinemaZoomIn);
        }
        else if (aKey.iCode == EKeyEnter || aKey.iCode == ' ')
            iUi.HandleCommandL(ECinemaPlay);
        else if (aKey.iCode == EKeyEscape)
            iUi.HandleCommandL(ECinemaStop);
        else if (aKey.iCode == EKeyUpArrow)
            iUi.HandleCommandL(ECinemaVolumeUp);
        else if (aKey.iCode == EKeyDownArrow)
            iUi.HandleCommandL(ECinemaVolumeDown);
        else if (aKey.iCode == EKeyLeftArrow)
            iUi.HandleCommandL(ECinemaSeekBack);
        else if (aKey.iCode == EKeyRightArrow)
            iUi.HandleCommandL(ECinemaSeekForward);
        else
            return EKeyWasNotConsumed;
        return EKeyWasConsumed;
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

    void DrawMeter(CWindowGc& aGc, const TRect& aRect, TInt aWidth) const
    {
        aGc.SetBrushStyle(CGraphicsContext::ESolidBrush);
        aGc.SetBrushColor(TRgb(219, 229, 237));
        aGc.DrawRect(aRect);
        if (aWidth > 0)
        {
            aGc.SetBrushColor(TRgb(52, 124, 163));
            aGc.DrawRect(TRect(aRect.iTl, TSize(aWidth, aRect.Height())));
        }
        aGc.SetBrushStyle(CGraphicsContext::ENullBrush);
    }

    void Draw(const TRect&) const
    {
        CWindowGc& gc = SystemGc();
        gc.SetBrushColor(TRgb(255, 255, 255));
        gc.Clear();
        gc.SetPenStyle(CGraphicsContext::ENullPen);
        gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
        gc.SetBrushColor(TRgb(21, 53, 75));
        gc.DrawRect(GridRect(0, 0, cinema::KControlPanelWidth, 16));
        gc.SetBrushStyle(CGraphicsContext::ENullBrush);
        gc.SetPenStyle(CGraphicsContext::ESolidPen);
        gc.SetPenColor(TRgb(255, 255, 255));
        gc.UseFont(iTitleFont);
        gc.DrawText(_L("Cinema"), TPoint(4, iTitleFont->AscentInPixels() + 1));
        gc.DiscardFont();

        gc.UseFont(iSmallFont);
        const TPtrC states[] = { _L("Ready"), _L("Playing"), _L("Pausing"), _L("Paused"), _L("Seeking") };
        const TPtrC zooms[] = { _L("0.5:1"), _L("1:1"), _L("2:1"), _L("Full screen"), _L("Fast full screen") };
        TBuf<45> status(states[iState]);
        status.Append(_L("  |  "));
        status.Append(zooms[iZoom]);
        gc.DrawText(status, GridRect(100, 0, cinema::KControlPanelWidth - 5, 16),
                    iSmallFont->AscentInPixels() + 2, CGraphicsContext::ERight, 0);
        gc.SetPenColor(TRgb(0, 0, 0));
        if (iName.Length())
        {
            DrawRow(gc, iName, 16);
            DrawRow(gc, iDetails, 28);
        }
        else
            DrawRow(gc, _L("Open a Cinepak AVI"), 16);
        DrawRow(gc, _L("Volume"), 41);
        DrawRow(gc, _L("Progress"), 56);

        TBuf<12> volume;
        volume.Format(_L("%d%%"), iVolume);
        gc.DrawText(volume, GridRect(265, 41, 315, 53),
                    iSmallFont->AscentInPixels(), CGraphicsContext::ERight, 0);
        TBuf<40> time;
        time.Format(_L("%u:%02u / "), iElapsed / 60, iElapsed % 60);
        if (iTotal)
            time.AppendFormat(_L("%u:%02u"), iTotal / 60, iTotal % 60);
        else
            time.Append(_L("--:--"));
        gc.DrawText(time, GridRect(202, 56, 315, 68),
                    iSmallFont->AscentInPixels(), CGraphicsContext::ERight, 0);
        gc.DiscardFont();

        gc.SetPenStyle(CGraphicsContext::ENullPen);
        const TRect volumeBar = GridRect(61, 43, 260, 51);
        const TRect progressBar = GridRect(61, 58, 199, 66);
        DrawMeter(gc, volumeBar, volumeBar.Width() * iVolume / 100);
        DrawMeter(gc, progressBar, iTotal ? progressBar.Width() * (iElapsed < iTotal ? iElapsed : iTotal) / iTotal : 0);
    }

    CEikAppUi& iUi;
    cinema::TViewOptions& iOptions;
    CEikCommandButton* iButtons[4];
    CFont* iSmallFont;
    CFont* iTitleFont;
    TInt iVolume, iZoom, iState;
    TUint iElapsed, iTotal, iDragRevision;
    TSize iClipSize;
    TRect iWorkArea;
    TPoint iDragOffset;
    TBool iDragging, iVolumeDrag;
    TBuf<96> iName, iDetails;
};

class CCinemaUi : public CEikAppUi
{
public:
    void ConstructL()
    {
        BaseConstructL();
        iTrace.Replace(iEikonEnv->FsSession(), _L("C:\\CinemaUi.txt"), EFileWrite);
        Trace(iTrace, _L8("ui_version"), 305);
        User::LeaveIfError(iOptions.CreateGlobal(cinema::KViewOptions, 4096, 4096));
        Options().iZoom = cinema::EHalf;
        Options().iVolume = 100;
        Options().iPauseRequested = EFalse;
        Options().iBlackBorders = ETrue;
        iUnmutedVolume = 100;
        Options().iForegroundGroup = iEikonEnv->RootWin().Identifier();
        Options().iVisibilityRequest = 0;
        Options().iVisibilityApplied = 0;
        iView = new(ELeave) CCinemaView(*this, Options());
        iView->ConstructL(ClientRect());
        iProcess = new(ELeave) CPlayerProcess(*iEikonEnv, iTrace, *iView);
        iMenuResume = CPeriodic::NewL(CActive::EPriorityLow);
        AddToStackL(iView);
        iViewOnStack = ETrue;
        iRefresh = CPeriodic::NewL(CActive::EPriorityLow);
        iRefresh->Start(40000, 40000, TCallBack(Refresh, this));
    }

    ~CCinemaUi()
    {
        delete iRefresh;
        delete iMenuResume;
        delete iProcess;
        if (iViewOnStack)
            RemoveFromStack(iView);
        delete iView;
        iOptions.Close();
        iTrace.Close();
    }

private:
    cinema::TViewOptions& Options() { return *reinterpret_cast<cinema::TViewOptions*>(iOptions.Base()); }

    static TInt Refresh(TAny* aContext)
    {
        CCinemaUi& self = *static_cast<CCinemaUi*>(aContext);
        TRAPD(error, self.iView->RefreshL(self.iProcess->Running()));
        if (error != KErrNone)
            Trace(self.iTrace, _L8("refresh_error"), error);
        return 1;
    }

    void HandleCommandL(TInt aCommand)
    {
        if (aCommand >= ECinemaVolumeBase && aCommand <= ECinemaVolumeBase + 100)
        {
            SetVolume(aCommand - ECinemaVolumeBase);
            return;
        }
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
            if (iProcess->IsActive())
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
        case ECinemaCycleZoom:
            if (!StepZoom(1))
                SetZoom(cinema::EHalf);
            break;
        case ECinemaZoomIn: StepZoom(1); break;
        case ECinemaZoomOut: StepZoom(-1); break;
        case ECinemaSeekBack: Seek(-5); break;
        case ECinemaSeekForward: Seek(5); break;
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
        {
            aMenuPane->SetItemDimmed(ECinemaDouble, !iView->CanZoom(cinema::EDouble));
            if (aMenuPane)
                aMenuPane->SetItemTextL(ECinemaBlackBorders,
                    Options().iBlackBorders ? _L("Black borders: On") : _L("Black borders: Off"));
        }
        WatchMenuClose();
    }

    void Seek(TInt aDelta)
    {
        if (!iProcess->Running())
            return;
        const TUint total = iView->TotalSeconds();
        const TUint position = Options().iSeekRequest != Options().iSeekApplied ?
            Options().iSeekTarget : Options().iPlayedSamples;
        const TUint limit = total && total <= KMaxTInt / 8000 ? total * 8000 - 1 : KMaxTInt;
        const TUint start = position < limit ? position : limit;
        const TUint step = (aDelta < 0 ? -aDelta : aDelta) * 8000;
        const TUint target = aDelta < 0 ? (start < step ? 0 : start - step) :
            (limit - start < step ? limit : start + step);
        if (target == position)
            return;
        Options().iSeekTarget = target;
        Options().iSeekRequest = Options().iSeekRequest + 1;
        Trace(iTrace, _L8("seek_requested_samples"), target);
    }

    TBool StepZoom(TInt aDirection)
    {
        const TInt zoom = Options().iZoom;
        if (zoom > cinema::EDouble)
        {
            if (aDirection > 0)
                return EFalse;
            const TInt next = iView->CanZoom(cinema::EDouble) ? cinema::EDouble : cinema::ENative;
            SetZoom(next);
            return ETrue;
        }
        const TInt next = zoom + aDirection;
        if (!iView->CanZoom(next))
            return EFalse;
        SetZoom(next);
        return ETrue;
    }

    void SetZoom(TInt aMode)
    {
        if (aMode <= cinema::EDouble && !iView->CanZoom(aMode))
            return;
        Options().iZoom = aMode;
        Refresh(this);
        if (!iMenuResume->IsActive())
            RequestVisibility(ETrue);
        Trace(iTrace, _L8("zoom_selected"), aMode);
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
        if (Options().iZoom <= cinema::EDouble && !iView->CanZoom(Options().iZoom))
            SetZoom(cinema::EHalf);
        Trace(iTrace, _L8("metadata_ready"));
        Start();
    }

    void Start()
    {
        iMenuResume->Cancel();
        Options().iPauseRequested = EFalse;
        Options().iPaused = EFalse;
        Options().iPlayedSamples = 0;
        Options().iSeekTarget = 0;
        Options().iSeekRequest = Options().iSeekApplied = 0;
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
    CPeriodic* iRefresh;
    TInt iUnmutedVolume;
    TBool iViewOnStack;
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
