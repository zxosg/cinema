#include <eikapp.h>
#include <eikappui.h>
#include <eikcfdlg.h>
#include <eikcmds.hrh>
#include <eikdoc.h>
#include <eikdialg.h>
#include <eikdialg.hrh>
#include <eikedwin.h>
#include <eikmenu.hrh>
#include <eikenv.h>
#include <eikmenub.h>
#include <eikcmbut.h>
#include <eiklabel.h>
#include <eiktxlbx.h>
#include <eiktxlbm.h>
#include <eiklbi.h>
#include <eiksbfrm.h>
#include <e32keys.h>
#include "avi_file.h"
#include "playback_clock.h"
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

class CFolderPathDialog : public CEikDialog
{
public:
    explicit CFolderPathDialog(TFileName& aPath) : iPath(aPath) {}

private:
    void PreLayoutDynInitL() { Editor()->SetTextL(&iPath); }
    TBool OkToExitL(TInt aButton)
    {
        if (aButton == EEikBidCancel)
            return ETrue;
        Editor()->GetText(iPath);
        iPath.Trim();
        return iPath.Length() != 0;
    }
    CEikEdwin* Editor() { return static_cast<CEikEdwin*>(Control(1)); }
    TFileName& iPath;
};

class CPlayerProcess : public CActive
{
public:
    CPlayerProcess(CEikonEnv& aEnv, RFile& aTrace, CCoeControl& aView, const TCallBack& aComplete)
        : CActive(EPriorityStandard), iEnv(aEnv), iProcess(), iTrace(aTrace), iView(aView), iComplete(aComplete)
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
        iProcess.SetPriority(EPriorityForeground);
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
        else if (!iComplete.CallBack())
            iEnv.InfoMsg(_L("Playback complete"));
    }

    void DoCancel() { iProcess.LogonCancel(iStatus); }

    CEikonEnv& iEnv;
    RProcess iProcess;
    RFile& iTrace;
    CCoeControl& iView;
    TCallBack iComplete;
};

class CFlatCommandButton : public CEikCommandButton
{
private:
    void Draw(const TRect&) const
    {
        CWindowGc& gc = SystemGc();
        const TRect bounds = Rect();
        gc.SetPenStyle(CGraphicsContext::ESolidPen);
        gc.SetPenColor(TRgb(93, 104, 127));
        gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
        gc.SetBrushColor(IsPressed() ? TRgb(162, 167, 193) : TRgb(213, 216, 233));
        gc.DrawRect(bounds);
        gc.SetBrushStyle(CGraphicsContext::ENullBrush);
    }
};

class CCinemaView : public CCoeControl, public MCoeControlObserver
{
public:
    CCinemaView(CEikAppUi& aUi, cinema::TViewOptions& aOptions)
        : iUi(aUi), iOptions(aOptions), iSmallFont(0), iTitleFont(0), iLabelFont(0), iVolume(100),
          iZoom(cinema::EHalf), iState(0), iElapsed(0), iTotal(0), iDragRevision(0), iClipSize(320, 240),
          iDragging(EFalse), iVolumeDrag(EFalse), iCloseTracking(EFalse), iCloseInside(EFalse),
          iLoopEnabled(EFalse), iPlaylistVisible(EFalse), iNativeClip(EFalse)
    {
        for (TInt i = 0; i < 6; ++i)
            iButtons[i] = 0;
    }
    ~CCinemaView()
    {
        for (TInt i = 0; i < 6; ++i)
            delete iButtons[i];
        if (iTitleFont)
            iCoeEnv->ReleaseScreenFont(iTitleFont);
        if (iLabelFont)
            iCoeEnv->ReleaseScreenFont(iLabelFont);
        if (iSmallFont)
            iCoeEnv->ReleaseScreenFont(iSmallFont);
    }

    void ConstructL(const TRect& aRect)
    {
        CreateWindowL();
        Window().PointerFilter(EPointerFilterDrag, 0);
        Window().SetShadowHeight(2);
        Window().SetShadowDisabled(EFalse);
        iWorkArea = aRect;
        TFontSpec small(_L("Arial"), 6 * 20);
        iSmallFont = iCoeEnv->CreateScreenFontL(small);
        small.iFontStyle.SetStrokeWeight(EStrokeWeightBold);
        iLabelFont = iCoeEnv->CreateScreenFontL(small);
        TFontSpec title(_L("Arial"), 8 * 20);
        title.iFontStyle.SetStrokeWeight(EStrokeWeightBold);
        iTitleFont = iCoeEnv->CreateScreenFontL(title);
        SetRectL(TRect(aRect.iTl, TSize(cinema::KControlPanelWidth, GridY(94))));
        MovePanel(aRect.iTl + TPoint(8, 120));
        const TPtrC labels[] = { _L("Play"), _L("Stop"), _L("Prev"), _L("Next"), _L("Zoom"), _L("Loop") };
        for (TInt i = 0; i < 6; ++i)
        {
            iButtons[i] = new(ELeave) CFlatCommandButton;
            iButtons[i]->SetContainerWindowL(*this);
            iButtons[i]->SetObserver(this);
            iButtons[i]->SetNonFocusing();
            iButtons[i]->SetBehavior(EEikButtonStaysClear);
            iButtons[i]->SetTextL(labels[i]);
            iButtons[i]->Label()->SetFont(iSmallFont);
            const TInt column = 4 + 52 * i;
            iButtons[i]->SetRectL(GridRect(column, 73, column + 50, 91));
            LayoutButtonLabel(i);
            iButtons[i]->ActivateL();
        }
        ActivateL();
    }

    void SetVolume(TInt aVolume)
    {
        iVolume = aVolume;
        DrawDeferred();
    }

    TBool HasFixedPalette() const { return iNativeClip; }

    void SetClip(const TDesC& aName, const cinema::AviFormat& aFormat, RFile& aTrace)
    {
        // R5 panics if Left() is asked for more than the source contains.
        const TInt length = Min(aName.Length(), iName.MaxLength());
        iName.Copy(TPtrC(aName.Ptr(), length));
        Trace(aTrace, _L8("metadata_filename_set"));
        iClipSize = TSize(aFormat.width, aFormat.height);
        iNativeClip = aFormat.codec == cinema::AviNativeTile;
        iDetails.Zero();
        iDetails.AppendNum(static_cast<TUint>(aFormat.width));
        iDetails.Append(_L("x"));
        iDetails.AppendNum(static_cast<TUint>(aFormat.height));
        if (iNativeClip)
            iDetails.Append(aFormat.nativePacketCompression ? _L(" | PNT4 | ") :
                aFormat.nativeFourColours ? _L(" | PNT3 | ") :
                aFormat.nativePatterns ? _L(" | PNT2 | ") : _L(" | PNT1 | "));
        else if (aFormat.codec == cinema::AviMsVideo1)
            iDetails.Append(_L(" | MS Video 1 | "));
        else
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

    void SetWorkArea(const TRect& aRect)
    {
        iWorkArea = aRect;
        MovePanel(Position());
    }

    void SetLoop(TBool aEnabled)
    {
        if (iLoopEnabled == aEnabled)
            return;
        iLoopEnabled = aEnabled;
        DrawDeferred();
    }

    void SetNavigation(TBool aEnabled)
    {
        for (TInt button = 2; button <= 3; ++button)
            if (!!iButtons[button]->IsDimmed() == !!aEnabled)
                iButtons[button]->SetDimmed(!aEnabled);
    }

    void SetControlsVisible(TBool aVisible)
    {
        if (!!IsVisible() == !!aVisible)
            return;
        if (!aVisible && (iDragging || iVolumeDrag || iCloseTracking))
        {
            SetPointerCapture(EFalse);
            iDragging = iVolumeDrag = iCloseTracking = iCloseInside = EFalse;
        }
        MakeVisible(aVisible);
    }

    void SetPlaylistVisible(TBool aVisible) { iPlaylistVisible = aVisible; }

    void RestorePosition(const TPoint& aPosition) { MovePanel(aPosition); }

    TUint TotalSeconds() const { return iTotal; }

    TBool CanZoom(TInt aZoom) const
    {
        if (aZoom < cinema::EHalf || aZoom > cinema::EDouble)
            return EFalse;
        if (aZoom == cinema::EDouble)
        {
            const TSize screen = iCoeEnv->ScreenDevice()->SizeInPixels();
            const TSize canvas = CanvasSize(aZoom);
            return canvas.iWidth <= screen.iWidth && canvas.iHeight <= screen.iHeight;
        }
        return CanDock(aZoom);
    }

    TBool CanDock(TInt aZoom) const
    {
        const TSize canvas = CanvasSize(aZoom);
        return Max(Size().iWidth, canvas.iWidth) <= iWorkArea.Width() &&
            Size().iHeight + canvas.iHeight <= iWorkArea.Height();
    }

    void ApplyCanvasDrag()
    {
        const TUint drag = iOptions.iCanvasDragRevision;
        if (drag != iDragRevision)
        {
            const TUint anchor = iOptions.iCanvasDragAnchor;
            iDragRevision = drag;
            MovePanel(TPoint(anchor & 0xffff, anchor >> 16));
        }
    }

    void RestoreCanvasOrigin()
    {
        iDragRevision = iOptions.iCanvasDragRevision;
        const TUint origin = iOptions.iWindowedCanvasOrigin;
        const TInt zoom = iOptions.iZoom;
        if (origin && !iOptions.iCanvasOnly && zoom < cinema::EFull && !iOptions.iUndockDouble)
            MovePanel(TPoint(origin & 0xffff, ((origin >> 16) & 0x7fff) + CanvasSize(zoom).iHeight));
    }

    void RefreshL(TBool aRunning)
    {
        if (!iOptions.iCanvasOnly)
            ApplyCanvasDrag();
        const TInt state = !aRunning ? 0 : (iOptions.iSeekRequest != iOptions.iSeekApplied ? 4 :
            (iOptions.iPaused ? 3 : (iOptions.iPauseRequested ? 2 : 1)));
        const TUint elapsed = iOptions.iPlayedSamples / 8000;
        if (state == iState && elapsed == iElapsed && iZoom == iOptions.iZoom)
            return;
        const TBool stateChanged = state != iState;
        if (stateChanged)
        {
            const TPtrC text = state == 0 ? _L("Play") : ((state == 1 || (state == 4 && !iOptions.iPauseRequested)) ? _L("Pause") : _L("Resume"));
            iButtons[0]->SetTextL(text);
            iButtons[0]->Label()->SetFont(iSmallFont);
            LayoutButtonLabel(0);
            iButtons[0]->DrawDeferred();
        }
        const TInt requestedZoom = iOptions.iZoom;
        const TInt zoom = requestedZoom >= cinema::EHalf && requestedZoom <= cinema::EFastFull ?
            requestedZoom : cinema::EHalf;
        const TBool zoomChanged = iZoom != zoom;
        iZoom = zoom;
        if (zoomChanged)
            MovePanel(Position());
        iState = state;
        iElapsed = elapsed;
        if (stateChanged || zoomChanged)
            DrawDeferred();
        else
        {
            Window().Invalidate(ProgressBarRect());
            Window().Invalidate(ProgressTimeRect());
        }
    }

private:
    TInt CountComponentControls() const { return 6; }
    CCoeControl* ComponentControl(TInt aIndex) const { return iButtons[aIndex]; }

    void HandleControlEventL(CCoeControl* aControl, TCoeEvent aEvent)
    {
        if (aEvent != EEventStateChanged)
            return;
        const TInt commands[] = { ECinemaPlay, ECinemaStop, ECinemaQueuePrevious,
                                  ECinemaQueueNext, ECinemaCycleZoom, ECinemaLoop };
        for (TInt i = 0; i < 6; ++i)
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
        const TInt zoom = iOptions.iZoom;
        iOptions.iUndockDouble = zoom == cinema::EDouble && !CanDock(zoom);
        const TSize canvas = CanvasSize(iOptions.iUndockDouble ? cinema::EHalf : zoom);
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
        const TRect meter = GridRect(61, 40, 195, 55);
        const TBool inClose = CloseRect().Contains(aEvent.iPosition);
        if (aEvent.iType == TPointerEvent::EButton1Down && inClose)
        {
            iCloseTracking = iCloseInside = ETrue;
            SetPointerCapture();
            DrawDeferred();
            return;
        }
        if (iCloseTracking)
        {
            iCloseInside = inClose;
            if (aEvent.iType == TPointerEvent::EButton1Up)
            {
                iCloseTracking = iCloseInside = EFalse;
                SetPointerCapture(EFalse);
                DrawDeferred();
                if (inClose)
                    iUi.HandleCommandL(EEikCmdExit);
                return;
            }
            DrawDeferred();
            return;
        }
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
        else if (aKey.iCode == 'f' || aKey.iCode == 'F')
            iUi.HandleCommandL(ECinemaToggleFastFull);
        else if (aKey.iCode == EKeyEnter || aKey.iCode == ' ')
            iUi.HandleCommandL(ECinemaPlay);
        else if (aKey.iCode == EKeyEscape)
            iUi.HandleCommandL(ECinemaStop);
        else if (aKey.iCode == EKeyUpArrow || aKey.iScanCode == EStdKeyUpArrow)
            iUi.HandleCommandL(iPlaylistVisible ? ECinemaQueueUp : ECinemaVolumeUp);
        else if (aKey.iCode == EKeyDownArrow || aKey.iScanCode == EStdKeyDownArrow)
            iUi.HandleCommandL(iPlaylistVisible ? ECinemaQueueDown : ECinemaVolumeDown);
        else if (aKey.iCode == EKeyLeftArrow || aKey.iScanCode == EStdKeyLeftArrow)
            iUi.HandleCommandL(ECinemaSeekBack);
        else if (aKey.iCode == EKeyRightArrow || aKey.iScanCode == EStdKeyRightArrow)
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

    void LayoutButtonLabel(TInt aIndex)
    {
        TRect label(iButtons[aIndex]->Rect());
        label.Shrink(2, 1);
        iButtons[aIndex]->Label()->SetRectL(label);
    }

    TRect CloseRect() const { return GridRect(303, 2, 318, 14); }

    void DrawRow(CWindowGc& aGc, const TDesC& aText, TInt aLeft, TInt aRight,
                 TInt aTop, const CFont& aFont,
                 CGraphicsContext::TTextAlign aAlign = CGraphicsContext::ELeft) const
    {
        const TInt ascent = Max(iSmallFont->AscentInPixels(), iLabelFont->AscentInPixels());
        const TInt descent = Max(iSmallFont->HeightInPixels() - iSmallFont->AscentInPixels(),
                                 iLabelFont->HeightInPixels() - iLabelFont->AscentInPixels());
        const TInt baseline = ascent + Max(0, (GridY(aTop + 14) - GridY(aTop) - ascent - descent) / 2);
        aGc.UseFont(&aFont);
        aGc.DrawText(aText, GridRect(aLeft, aTop, aRight, aTop + 14),
                     baseline, aAlign, 0);
        aGc.DiscardFont();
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

    TRect ProgressBarRect() const { return GridRect(61, 59, 195, 67); }
    TRect ProgressTimeRect() const { return GridRect(250, 56, 316, 70); }

    void DrawProgress(CWindowGc& aGc) const
    {
        aGc.SetPenStyle(CGraphicsContext::ESolidPen);
        aGc.SetPenColor(TRgb(0, 0, 0));
        TBuf<40> time;
        time.Format(_L("%u:%02u / "), iElapsed / 60, iElapsed % 60);
        if (iTotal)
            time.AppendFormat(_L("%u:%02u"), iTotal / 60, iTotal % 60);
        else
            time.Append(_L("--:--"));
        DrawRow(aGc, _L("Time/Total:"), 202, 249, 56, *iLabelFont);
        DrawRow(aGc, time, 250, 316, 56, *iSmallFont, CGraphicsContext::ERight);
        aGc.SetPenStyle(CGraphicsContext::ENullPen);
        const TRect progressBar = ProgressBarRect();
        const TUint elapsed = iElapsed < iTotal ? iElapsed : iTotal;
        DrawMeter(aGc, progressBar, iTotal ? progressBar.Width() * elapsed / iTotal : 0);
    }

    void Draw(const TRect& aRect) const
    {
        CWindowGc& gc = SystemGc();
        gc.SetBrushColor(TRgb(255, 255, 255));
        const TRect progress = GridRect(61, 56, 316, 70);
        if (aRect.iTl.iX >= progress.iTl.iX && aRect.iTl.iY >= progress.iTl.iY &&
            aRect.iBr.iX <= progress.iBr.iX && aRect.iBr.iY <= progress.iBr.iY)
        {
            gc.Clear(aRect);
            DrawProgress(gc);
            return;
        }
        gc.Clear();
        gc.SetPenStyle(CGraphicsContext::ENullPen);
        gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
        gc.SetBrushColor(TRgb(21, 53, 75));
        gc.DrawRect(GridRect(1, 1, cinema::KControlPanelWidth - 1, 16));
        gc.SetBrushColor(TRgb(187, 220, 247));
        gc.DrawRect(GridRect(170, 2, 300, 14));
        gc.SetBrushColor(iCloseInside ? TRgb(176, 0, 0) : TRgb(255, 0, 0));
        gc.DrawRect(CloseRect());
        gc.SetBrushStyle(CGraphicsContext::ENullBrush);
        gc.SetPenStyle(CGraphicsContext::ESolidPen);
        gc.SetPenColor(TRgb(255, 255, 255));
        gc.UseFont(iTitleFont);
        gc.DrawText(_L("Cinema"), TPoint(4, iTitleFont->AscentInPixels() + 2));
        gc.DiscardFont();

        const TRect close = CloseRect();
        gc.DrawLine(close.iTl + TPoint(4, 3), close.iBr - TPoint(5, 4));
        gc.DrawLine(TPoint(close.iBr.iX - 5, close.iTl.iY + 3),
                    TPoint(close.iTl.iX + 4, close.iBr.iY - 4));
        gc.UseFont(iSmallFont);
        const TPtrC states[] = { _L("Ready"), _L("Playing"), _L("Pausing"), _L("Paused"), _L("Seeking") };
        const TPtrC zooms[] = { _L("0.5:1"), _L("1:1"), _L("2:1"), _L("Full"), _L("Fast full") };
        TBuf<45> status(states[iState]);

        gc.SetPenColor(TRgb(0, 0, 0));
        gc.DrawText(status, GridRect(173, 2, 298, 14),
                    iSmallFont->AscentInPixels() + 1, CGraphicsContext::ERight, 0);
        gc.DiscardFont();
        DrawRow(gc, _L("File:"), 5, 60, 16, *iLabelFont);
        DrawRow(gc, _L("Format:"), 5, 60, 28, *iLabelFont);
        DrawRow(gc, _L("Volume:"), 5, 60, 41, *iLabelFont);
        DrawRow(gc, _L("Progress:"), 5, 60, 56, *iLabelFont);
        TBuf<96> filename(iName.Length() ? TPtrC(iName) : _L("Open an AVI"));
        if (iSmallFont->TextWidthInPixels(filename) > 168)
        {
            while (filename.Length() && iSmallFont->TextWidthInPixels(filename) +
                iSmallFont->TextWidthInPixels(_L("...")) > 168)
                filename.SetLength(filename.Length() - 1);
            filename.Append(_L("..."));
        }
        DrawRow(gc, filename, 61, 233, 16, *iSmallFont);
        DrawRow(gc, _L("Zoom:"), 238, 267, 16, *iLabelFont);
        DrawRow(gc, zooms[iZoom], 267, 316, 16, *iSmallFont, CGraphicsContext::ERight);
        DrawRow(gc, iDetails, 61, 315, 28, *iSmallFont);
        TBuf<12> volume;
        volume.Format(_L("%d%%"), iVolume);
        DrawRow(gc, volume, 198, 235, 41, *iSmallFont, CGraphicsContext::ERight);
        DrawRow(gc, _L("Loop:"), 247, 275, 41, *iLabelFont);
        DrawRow(gc, iLoopEnabled ? _L("On") : _L("Off"), 278, 316, 41, *iSmallFont, CGraphicsContext::ERight);
        gc.SetPenStyle(CGraphicsContext::ENullPen);
        const TRect volumeBar = GridRect(61, 44, 195, 52);
        DrawMeter(gc, volumeBar, volumeBar.Width() * iVolume / 100);
        DrawProgress(gc);
        gc.SetPenStyle(CGraphicsContext::ESolidPen);
        gc.SetPenColor(TRgb(205, 205, 205));
        const TInt rows[] = {16, 28, 40, 55, 70};
        for (TInt i = 0; i < 5; ++i)
            gc.DrawLine(TPoint(1, GridY(rows[i])), TPoint(Size().iWidth - 1, GridY(rows[i])));
        gc.SetPenColor(TRgb(0, 0, 0));
        gc.DrawRect(TRect(TPoint(0, 0), Size()));
    }

    CEikAppUi& iUi;
    cinema::TViewOptions& iOptions;
    CEikCommandButton* iButtons[6];
    CFont* iSmallFont;
    CFont* iTitleFont;
    CFont* iLabelFont;
    TInt iVolume, iZoom, iState;
    TUint iElapsed, iTotal, iDragRevision;
    TSize iClipSize;
    TRect iWorkArea;
    TPoint iDragOffset;
    TBool iDragging, iVolumeDrag, iCloseTracking, iCloseInside, iLoopEnabled, iPlaylistVisible, iNativeClip;
    TBuf<96> iName, iDetails;
};

class CPlaylistListBox : public CEikTextListBox
{
public:
    explicit CPlaylistListBox(const CFont& aFont) : iFont(aFont) {}

private:
    void CreateItemDrawerL()
    {
        iItemDrawer = new(ELeave) CTextListItemDrawer(Model(), &iFont);
    }

    const CFont& iFont;
};

class CPlaylistPane : public CCoeControl, public MCoeControlObserver,
                      public MEikListBoxObserver, public MDesCArray
{
public:
    enum { PanelWidth = 242, PanelHeight = 155 };

    CPlaylistPane(CEikAppUi& aUi, const CArrayFixFlat<TFileName>& aQueue, const TInt& aPlaying)
        : iUi(aUi), iQueue(aQueue), iPlaying(aPlaying), iList(0), iFont(0), iRowFont(0)
    {
        for (TInt i = 0; i < 5; ++i)
            iButtons[i] = 0;
    }

    ~CPlaylistPane()
    {
        for (TInt i = 0; i < 5; ++i)
            delete iButtons[i];
        delete iList;
        if (iRowFont)
            iCoeEnv->ReleaseScreenFont(iRowFont);
        if (iFont)
            iCoeEnv->ReleaseScreenFont(iFont);
    }

    void ConstructL(const TPoint& aPosition)
    {
        CreateWindowL();
        SetRectL(TRect(aPosition, TSize(PanelWidth, PanelHeight)));
        TFontSpec font(_L("Arial"), 6 * 20);
        iFont = iCoeEnv->CreateScreenFontL(font);
        iRowFont = iCoeEnv->CreateScreenFontL(TFontSpec(_L("Arial"), 8 * 20));
        iList = new(ELeave) CPlaylistListBox(*iRowFont);
        iList->SetContainerWindowL(*this);
        iList->ConstructL(this);
        iList->Model()->SetItemTextArray(this);
        iList->Model()->SetOwnershipType(ELbmDoesNotOwnItemArray);
        iList->SetListBoxObserver(this);
        iList->SetItemHeightL(iRowFont->HeightInPixels() + 2);
        iList->CreateScrollBarFrameL()->SetScrollBarVisibilityL(
            CEikScrollBarFrame::EOff, CEikScrollBarFrame::EAuto);
        iList->SetRectL(TRect(4, 17, PanelWidth - 4, PanelHeight - 23));
        iList->ActivateL();
        const TPtrC labels[] = { _L("Add file"), _L("Folder"), _L("Remove"), _L("Cancel"), _L("OK") };
        const TInt buttonWidth = (PanelWidth - 8) / 5;
        for (TInt i = 0; i < 5; ++i)
        {
            iButtons[i] = new(ELeave) CEikCommandButton;
            iButtons[i]->SetContainerWindowL(*this);
            iButtons[i]->SetObserver(this);
            iButtons[i]->SetNonFocusing();
            iButtons[i]->SetBehavior(EEikButtonStaysClear);
            iButtons[i]->SetTextL(labels[i]);
            iButtons[i]->Label()->SetFont(iFont);
            iButtons[i]->SetRectL(TRect(4 + buttonWidth * i, PanelHeight - 21,
                                        2 + buttonWidth * (i + 1), PanelHeight - 3));
            iButtons[i]->ActivateL();
        }
        MakeVisible(EFalse);
        ActivateL();
    }

    TInt Selected() const { return iList->CurrentItemIndex(); }

    void MoveSelection(TInt aDirection)
    {
        if (iQueue.Count())
            iList->SetCurrentItemIndexAndDraw(Max(0, Min(Selected() + aDirection, iQueue.Count() - 1)));
    }

    void RefreshL(TInt aSelected, TInt aCountChange)
    {
        if (aCountChange > 0)
            iList->HandleItemAdditionL();
        else if (aCountChange < 0)
            iList->HandleItemRemovalL();
        if (iQueue.Count())
            iList->SetCurrentItemIndexAndDraw(Max(0, Min(aSelected, iQueue.Count() - 1)));
        iList->DrawDeferred();
    }

private:
    TInt MdcaCount() const { return iQueue.Count(); }

    TPtrC MdcaPoint(TInt aIndex) const
    {
        const TParsePtrC path(iQueue.At(aIndex));
        const TPtrC name = path.NameAndExt();
        iRowText.Copy(aIndex == iPlaying ? _L("> ") : _L("  "));
        iRowText.Append(TPtrC(name.Ptr(), Min(name.Length(), iRowText.MaxLength() - iRowText.Length())));
        return iRowText;
    }

    TInt CountComponentControls() const { return 6; }
    CCoeControl* ComponentControl(TInt aIndex) const
    {
        return aIndex == 0 ? static_cast<CCoeControl*>(iList) : iButtons[aIndex - 1];
    }

    void HandleControlEventL(CCoeControl* aControl, TCoeEvent aEvent)
    {
        if (aEvent != EEventStateChanged)
            return;
        const TInt commands[] = { ECinemaQueueAdd, ECinemaQueueAddFolder, ECinemaQueueRemove,
                                  ECinemaQueueCancel, ECinemaQueueOk };
        for (TInt i = 0; i < 5; ++i)
            if (iButtons[i] == aControl)
                iUi.HandleCommandL(commands[i]);
    }

    void HandleListBoxEventL(CEikListBox*, TListBoxEvent aEvent)
    {
        if (aEvent == EEventEnterKeyPressed || aEvent == EEventItemDoubleClicked)
            iUi.HandleCommandL(ECinemaQueuePlay);
    }

    TKeyResponse OfferKeyEventL(const TKeyEvent& aKey, TEventCode aType)
    {
        if (aType != EEventKey || (aKey.iModifiers & EModifierCtrl))
            return EKeyWasNotConsumed;
        if (aKey.iCode == 'f' || aKey.iCode == 'F')
            iUi.HandleCommandL(ECinemaToggleFastFull);
        else if (aKey.iCode == EKeyEscape)
            iUi.HandleCommandL(ECinemaPlaylist);
        else if (aKey.iCode == EKeyEnter)
            iUi.HandleCommandL(ECinemaQueuePlay);
        else if (aKey.iCode == EKeyBackspace || aKey.iCode == EKeyDelete)
            iUi.HandleCommandL(ECinemaQueueRemove);
        else if (aKey.iCode == EKeyUpArrow || aKey.iCode == EKeyDownArrow ||
                 aKey.iScanCode == EStdKeyUpArrow || aKey.iScanCode == EStdKeyDownArrow)
        {
            const TBool up = aKey.iCode == EKeyUpArrow || aKey.iScanCode == EStdKeyUpArrow;
            MoveSelection(up ? -1 : 1);
        }
        else if (aKey.iCode == EKeyLeftArrow || aKey.iScanCode == EStdKeyLeftArrow)
            iUi.HandleCommandL(ECinemaSeekBack);
        else if (aKey.iCode == EKeyRightArrow || aKey.iScanCode == EStdKeyRightArrow)
            iUi.HandleCommandL(ECinemaSeekForward);
        else
            return iList->OfferKeyEventL(aKey, aType);
        return EKeyWasConsumed;
    }

    void Draw(const TRect&) const
    {
        CWindowGc& gc = SystemGc();
        gc.SetBrushColor(TRgb(255, 255, 255));
        gc.Clear();
        gc.SetPenStyle(CGraphicsContext::ENullPen);
        gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
        gc.SetBrushColor(TRgb(21, 53, 75));
        gc.DrawRect(TRect(0, 0, PanelWidth, 15));
        gc.SetBrushStyle(CGraphicsContext::ENullBrush);
        gc.SetPenStyle(CGraphicsContext::ESolidPen);
        gc.SetPenColor(TRgb(255, 255, 255));
        gc.UseFont(iFont);
        gc.DrawText(_L("Playlist"), TPoint(4, iFont->AscentInPixels() + 2));
        gc.DiscardFont();
    }

    CEikAppUi& iUi;
    const CArrayFixFlat<TFileName>& iQueue;
    const TInt& iPlaying;
    CEikTextListBox* iList;
    CFont* iFont;
    CFont* iRowFont;
    CEikCommandButton* iButtons[5];
    mutable TFileName iRowText;
};

class CCinemaUi : public CEikAppUi
{
public:
    void ConstructL()
    {
        BaseConstructL();
        User::LeaveIfError(iOptions.CreateGlobal(cinema::KViewOptions, 4096, 4096));
        // R5 can expose old page contents when a named chunk is created.
        Mem::FillZ(iOptions.Base(), sizeof(cinema::TViewOptions));
        iLastTapZoom = 0;
        iPreferredZoom = iReturnZoom = cinema::EHalf;
        Options().iZoom = iPreferredZoom;
        Options().iVolume = 100;
        Options().iPauseRequested = EFalse;
        Options().iBlackBorders = ETrue;
        iUnmutedVolume = 100;
        Options().iForegroundGroup = iEikonEnv->RootWin().Identifier();
        Options().iVisibilityRequest = 0;
        Options().iVisibilityApplied = 0;
        iView = new(ELeave) CCinemaView(*this, Options());
        iView->ConstructL(ClientRect());
        TRAPD(settingsError, RestoreSettingsL());
        if (settingsError != KErrNone && settingsError != KErrNotFound)
            Trace(iTrace, _L8("settings_load_error"), settingsError);
        iQueue = new(ELeave) CArrayFixFlat<TFileName>(8);
        iDraft = new(ELeave) CArrayFixFlat<TFileName>(8);
        iQueueSelection = iQueueCurrent = -1;
        TRAPD(loadError, RestoreQueueL());
        if (loadError != KErrNone)
        {
            iQueue->Reset();
            Trace(iTrace, _L8("playlist_load_error"), loadError);
        }
        iProcess = new(ELeave) CPlayerProcess(*iEikonEnv, iTrace, *iView,
                                             TCallBack(AdvanceQueue, this));
        iMenuResume = CPeriodic::NewL(CActive::EPriorityLow);
        iQueuePlay = CIdle::NewL(CActive::EPriorityStandard);
        AddToStackL(iView);
        iViewOnStack = ETrue;
        iRefresh = CPeriodic::NewL(CActive::EPriorityLow);
        iRefresh->Start(40000, 40000, TCallBack(Refresh, this));
    }

    ~CCinemaUi()
    {
        if (iRefresh)
            iRefresh->Cancel();
        delete iQueuePlay;
        delete iMenuResume;
        ShutdownPlayback();
        delete iProcess;
        if (iPaneOnStack)
        {
            RemoveFromStack(iPlaylist);
        }
        if (iRefresh)
        {
            SaveQueue();
            TRAPD(error, SaveSettingsL());
            if (error != KErrNone)
                Trace(iTrace, _L8("settings_save_error"), error);
        }
        delete iRefresh;
        delete iPlaylist;
        delete iDraft;
        delete iQueue;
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
        self.UpdateForeground();
        self.RecordTapZoom();
        TRAPD(error, self.iView->RefreshL(self.iProcess->Running()));
        self.PositionPlaylist();
        self.iView->SetNavigation(self.iQueue->Count() > 0);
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
            iQueuePlay->Cancel();
            if (iProcess->IsActive())
                StopPlayback();
            break;
        case ECinemaNearest:
        case ECinemaBayer2:
        case ECinemaBayer4:
        case ECinemaCycleDither:
            if (iView->HasFixedPalette())
                break;
            Options().iPaletteMode = aCommand == ECinemaCycleDither ?
                (Options().iPaletteMode + 1) % (cinema::PaletteBayer4 + 1) : aCommand - ECinemaNearest;
            Trace(iTrace, _L8("palette_selected"), Options().iPaletteMode);
            break;
        case ECinemaHalf: SetZoom(cinema::EHalf); break;
        case ECinemaNative: SetZoom(cinema::ENative); break;
        case ECinemaDouble: SetZoom(cinema::EDouble); break;
        case ECinemaFull: SetZoom(cinema::EFull); break;
        case ECinemaWindowedLcd:
            Options().iWindowedLcd = !Options().iWindowedLcd;
            Trace(iTrace, _L8("windowed_lcd"), Options().iWindowedLcd);
            break;
        case ECinemaFastFull: SetZoom(cinema::EFastFull); break;
        case ECinemaToggleFastFull:
            SetZoom(Options().iZoom == cinema::EFastFull ? iReturnZoom : cinema::EFastFull);
            break;
        case ECinemaLoop: iLoop = !iLoop; iView->SetLoop(iLoop); break;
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
        case ECinemaPlaylist: TogglePlaylistL(); break;
        case ECinemaQueueAdd:
        case ECinemaQueueAddFolder:
            if (!iPaneOnStack)
                TogglePlaylistL();
            if (aCommand == ECinemaQueueAdd)
                AddQueueItemL();
            else
                AddQueueFolderL();
            break;
        case ECinemaAbout: AboutL(); break;
        case ECinemaQueueRemove:
            if (iPaneOnStack)
                RemoveQueueItemL();
            break;
        case ECinemaQueuePlay: PlaySelectedDraftItemL(); break;
        case ECinemaQueueCancel: if (iPaneOnStack) ClosePlaylist(); break;
        case ECinemaQueueOk: if (iPaneOnStack) CommitDraftL(); break;
        case ECinemaQueuePrevious: StepQueueL(-1); break;
        case ECinemaQueueNext: StepQueueL(1); break;
        case ECinemaQueueUp: if (iPaneOnStack) iPlaylist->MoveSelection(-1); break;
        case ECinemaQueueDown: if (iPaneOnStack) iPlaylist->MoveSelection(1); break;
        case ECinemaHideControls:
            iControlsHidden = !iControlsHidden;
            UpdateControlsVisibility();
            break;
        case ECinemaAlwaysOnTop: Options().iAlwaysOnTop = !Options().iAlwaysOnTop; break;
        case ECinemaDebugLogs: SetDebugLogs(!Options().iDebugLogs); break;
        case EEikCmdExit: ShutdownPlayback(); Exit(); break;
        }
    }

    void UpdateControlsVisibility()
    {
        const TBool visible = iWasForeground && !iControlsHidden;
        const TBool showingControls = visible && Options().iCanvasOnly;
        Options().iCanvasOnly = !visible;
        if (showingControls)
        {
            if (Options().iWindowedCanvasOrigin)
                iView->RestoreCanvasOrigin();
            else
                iView->ApplyCanvasDrag();
        }
        iView->SetControlsVisible(visible);
        if (iPaneOnStack && !!iPlaylist->IsVisible() != !!visible)
            iPlaylist->MakeVisible(visible);
    }

    void UpdateForeground()
    {
        const TUint activation = Options().iCanvasActivateRevision;
        if (activation != iCanvasActivation)
        {
            iCanvasActivation = activation;
            if (iProcess && iProcess->Running() && Options().iAlwaysOnTop)
            {
                iControlsHidden = EFalse;
                iEikonEnv->RootWin().SetOrdinalPosition(0);
                iEikonEnv->WsSession().Flush();
            }
        }
        const TBool foreground = iEikonEnv->WsSession().GetFocusWindowGroup() ==
            Options().iForegroundGroup;
        if (foreground && !iWasForeground)
            iControlsHidden = EFalse;
        iWasForeground = foreground;
        UpdateControlsVisibility();
    }

    void ShutdownPlayback()
    {
        if (!iProcess || !iProcess->Running())
            return;
        Options().iStopRequested = ETrue;
        for (TInt attempt = 0; iProcess->Running() && attempt < 30; ++attempt)
            User::After(10000);
        iProcess->Stop();
    }

    void SetDebugLogs(TBool aEnabled)
    {
        Options().iDebugLogs = aEnabled;
        if (!aEnabled)
            iTrace.Close();
        else if (!iTrace.SubSessionHandle())
        {
            OpenTrace(iEikonEnv->FsSession(), iTrace, _L("C:\\CinemaUi.txt"));
            Trace(iTrace, _L8("ui_version"), 330);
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
        ShutdownPlayback();
        iEikonEnv->InfoMsg(_L("Playback stopped"));
    }

    void WatchMenuClose()
    {
        if (Options().iMenuHold && !iMenuResume->IsActive())
            iMenuResume->Start(100000, 100000, TCallBack(CheckMenuClosed, this));
    }

    void HoldForMenuL()
    {
        if (!iProcess || !iProcess->Running() || Options().iMenuHold)
            return;
        const TInt zoom = Options().iZoom;
        const TInt mode = zoom >= cinema::EFull ||
            (zoom == cinema::EDouble && Options().iUndockDouble) ?
            cinema::EMenuFull : cinema::EMenuWindowed;
        RWindowGroup& root = iEikonEnv->RootWin();
        const TInt priority = iEikonEnv->WsSession().GetWindowGroupOrdinalPriority(root.Identifier());
        root.SetOrdinalPosition(0, priority);
        iEikonEnv->WsSession().Flush();
        Options().iMenuUiPriority = priority;
        Options().iMenuHold = mode;
        WatchMenuClose();
        for (TInt attempt = 0; Options().iMenuApplied != mode && iProcess->Running() &&
             attempt < 30; ++attempt)
            User::After(10000);
        const TBool acknowledged = Options().iMenuApplied == mode || !iProcess->Running();
        Trace(iTrace, _L8("menu_hold"), acknowledged ? mode : KErrTimedOut);
        if (!acknowledged)
            User::Leave(KErrTimedOut);
    }

    void ReleaseMenuHold()
    {
        if (Options().iMenuHold)
            Trace(iTrace, _L8("menu_released"), Options().iPauseRequested);
        Options().iMenuHold = cinema::EMenuClosed;
        iMenuResume->Cancel();
    }

    static TInt CheckMenuClosed(TAny* aContext)
    {
        return static_cast<CCinemaUi*>(aContext)->ResumeWhenMenuCloses();
    }

    TInt ResumeWhenMenuCloses()
    {
        if (!iProcess->Running())
        {
            ReleaseMenuHold();
            return 0;
        }

        CEikMenuBar* bar = MenuBar();
        if ((bar && bar->IsVisible()) ||
            iEikonEnv->WsSession().GetFocusWindowGroup() != Options().iForegroundGroup)
            return 1;

        ReleaseMenuHold();
        return 0;
    }

    void DynInitMenuBarL(TInt aResourceId, CEikMenuBar* aMenuBar)
    {
        HoldForMenuL();
        CEikAppUi::DynInitMenuBarL(aResourceId, aMenuBar);
        WatchMenuClose();
    }

    void DynInitMenuPaneL(TInt aResourceId, CEikMenuPane* aMenuPane)
    {
        HoldForMenuL();
        CEikAppUi::DynInitMenuPaneL(aResourceId, aMenuPane);
        if (aResourceId == R_CINEMA_FILE)
            aMenuPane->SetItemDimmed(ECinemaOpen, iProcess->Running());
        if (aResourceId == R_CINEMA_PLAYBACK)
        {
            const TBool active = iProcess->Running();
            aMenuPane->SetItemDimmed(ECinemaPlay, !active && !iInput.Length());
            aMenuPane->SetItemDimmed(ECinemaStop, !active);
            aMenuPane->SetItemDimmed(ECinemaSeekBack, !active);
            aMenuPane->SetItemDimmed(ECinemaSeekForward, !active);
            aMenuPane->SetItemTextL(ECinemaLoop, iLoop ? _L("Loop video: On") : _L("Loop video: Off"));
        }
        if (aResourceId == R_CINEMA_PLAYLIST)
        {
            const TBool hasClips = iQueue->Count() > 0;
            aMenuPane->SetItemTextL(ECinemaPlaylist,
                iPaneOnStack ? _L("Hide playlist") : _L("Show playlist"));
            aMenuPane->SetItemDimmed(ECinemaQueueRemove, !iPaneOnStack || !iDraft->Count());
            aMenuPane->SetItemDimmed(ECinemaQueuePrevious, !hasClips);
            aMenuPane->SetItemDimmed(ECinemaQueueNext, !hasClips);
        }
        if (aResourceId == R_CINEMA_DISPLAY)
        {
            aMenuPane->SetItemDimmed(ECinemaZoomIn, NextZoom(1) < 0);
            aMenuPane->SetItemDimmed(ECinemaZoomOut, NextZoom(-1) < 0);
            aMenuPane->SetItemTextL(ECinemaWindowedLcd, Options().iWindowedLcd ?
                _L("Experimental LCD: On") : _L("Experimental LCD: Off"));
            aMenuPane->SetItemTextL(ECinemaBlackBorders,
                Options().iBlackBorders ? _L("Black borders: On") : _L("Black borders: Off"));
            aMenuPane->SetItemTextL(ECinemaHideControls,
                iControlsHidden ? _L("Show controls") : _L("Hide controls"));
            aMenuPane->SetItemTextL(ECinemaAlwaysOnTop, Options().iAlwaysOnTop ?
                _L("Always on top: On") : _L("Always on top: Off"));
        }
        if (aResourceId == R_CINEMA_ZOOM_TO)
        {
            const TInt commands[] = { ECinemaHalf, ECinemaNative, ECinemaDouble,
                                      ECinemaFull, ECinemaFastFull };
            const TInt zoom = Options().iZoom;
            for (TInt mode = cinema::EHalf; mode <= cinema::EFastFull; ++mode)
            {
                aMenuPane->SetItemButtonState(commands[mode], mode == zoom ? EEikMenuItemSymbolOn : 0);
                if (mode <= cinema::EDouble)
                    aMenuPane->SetItemDimmed(commands[mode], !iView->CanZoom(mode));
            }
        }
        if (aResourceId == R_CINEMA_COLOUR)
        {
            const TInt commands[] = { ECinemaNearest, ECinemaBayer2, ECinemaBayer4 };
            const TInt selected = Options().iPaletteMode;
            for (TInt mode = cinema::PaletteNearest; mode <= cinema::PaletteBayer4; ++mode)
            {
                aMenuPane->SetItemDimmed(commands[mode], iView->HasFixedPalette());
                aMenuPane->SetItemButtonState(commands[mode],
                    !iView->HasFixedPalette() && mode == selected ? EEikMenuItemSymbolOn : 0);
            }
        }
        if (aResourceId == R_CINEMA_ABOUT)
            aMenuPane->SetItemTextL(ECinemaDebugLogs, Options().iDebugLogs ?
                _L("Debug logs: On") : _L("Debug logs: Off"));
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

    void RecordTapZoom()
    {
        const TUint change = Options().iTapZoomRevision;
        if (change != iLastTapZoom)
        {
            iLastTapZoom = change;
            const TInt zoom = Options().iTapZoom;
            if (zoom >= cinema::EHalf && zoom <= cinema::EFastFull)
                iPreferredZoom = zoom;
        }
    }

    TInt NextZoom(TInt aDirection)
    {
        const TInt zoom = Options().iZoom;
        if (zoom > cinema::EDouble)
        {
            if (aDirection > 0)
                return -1;
            return iView->CanZoom(cinema::EDouble) ? cinema::EDouble : cinema::ENative;
        }
        const TInt next = zoom + aDirection;
        return iView->CanZoom(next) ? next : -1;
    }

    TBool StepZoom(TInt aDirection)
    {
        const TInt next = NextZoom(aDirection);
        if (next < 0)
            return EFalse;
        SetZoom(next);
        return ETrue;
    }

    void SetZoom(TInt aMode)
    {
        if (aMode <= cinema::EDouble && !iView->CanZoom(aMode))
            return;
        RecordTapZoom();
        if (aMode == cinema::EFastFull && iPreferredZoom != cinema::EFastFull)
            iReturnZoom = Options().iZoom;
        iPreferredZoom = aMode;
        ApplyZoom(aMode);
        if (!iMenuResume->IsActive())
            RequestVisibility(ETrue);
        Trace(iTrace, _L8("zoom_selected"), aMode);
    }

    void ApplyZoom(TInt aMode)
    {
        if (iPaneOnStack && (aMode >= cinema::EFull ||
            (aMode == cinema::EDouble && !iView->CanDock(aMode))))
            ClosePlaylist();
        Options().iZoom = aMode;
        Refresh(this);
    }

    void AboutL()
    {
        HideVideoForUiL();
        iMenuResume->Cancel();
        TRAPD(result, (new(ELeave) CEikDialog)->ExecuteLD(R_CINEMA_CREDITS));
        RequestVisibility(ETrue);
        ReleaseMenuHold();
        User::LeaveIfError(result);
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

    static TInt AdvanceQueue(TAny* aContext)
    {
        return static_cast<CCinemaUi*>(aContext)->AdvanceQueue();
    }

    TInt AdvanceQueue()
    {
        if (iQueuePlay->IsActive())
            return 0;
        if (iLoop && iInput.Length())
        {
            Start();
            return iProcess->Running();
        }
        if (iQueueCurrent < 0 || iQueueCurrent + 1 >= iQueue->Count())
        {
            RecordTapZoom();
            Options().iZoom = iPreferredZoom;
            Refresh(this);
            return 0;
        }
        TRAPD(error, PlayQueueL(iQueueCurrent + 1));
        if (error != KErrNone)
            iEikonEnv->HandleError(error);
        return error == KErrNone && iProcess->Running();
    }

    static TInt FindQueueItem(const CArrayFixFlat<TFileName>& aQueue, const TDesC& aPath)
    {
        for (TInt i = 0; i < aQueue.Count(); ++i)
            if (aQueue.At(i).CompareF(aPath) == 0)
                return i;
        return -1;
    }

    TInt FindQueueItem(const TDesC& aPath) const { return FindQueueItem(*iQueue, aPath); }

    TInt QueuePosition() const { return iQueueCurrent >= 0 ? iQueueCurrent : iQueueSelection; }

    void ClosePlaylist()
    {
        RemoveFromStack(iPlaylist);
        iPaneOnStack = EFalse;
        iPlaylist->MakeVisible(EFalse);
        iView->SetPlaylistVisible(EFalse);
        iView->SetWorkArea(ClientRect());
    }

    void TogglePlaylistL()
    {
        if (iPaneOnStack)
        {
            ClosePlaylist();
            return;
        }

        const TRect work = ClientRect();
        const TInt oldCount = iDraft->Count();
        iDraft->Reset();
        for (TInt i = 0; i < iQueue->Count(); ++i)
            iDraft->AppendL(iQueue->At(i));
        iDraftFolder.Copy(iLastFolder);
        iDraftCurrent = FindQueueItem(*iDraft, iInput);
        if (!iPlaylist)
        {
            CPlaylistPane* pane = new(ELeave) CPlaylistPane(*this, *iDraft, iDraftCurrent);
            CleanupStack::PushL(pane);
            pane->ConstructL(TPoint(work.iBr.iX - CPlaylistPane::PanelWidth, work.iTl.iY));
            iPlaylist = pane;
            CleanupStack::Pop();
        }
        TRect playerArea = work;
        playerArea.iBr.iX -= CPlaylistPane::PanelWidth + 4;
        if (playerArea.Width() >= cinema::KControlPanelWidth)
        {
            iView->SetWorkArea(playerArea);
            if (Options().iZoom >= cinema::EFull || !iView->CanDock(Options().iZoom))
                ApplyZoom(cinema::EHalf);
        }
        iPlaylist->RefreshL(iQueueSelection, iDraft->Count() - oldCount);
        AddToStackL(iPlaylist);
        iPaneOnStack = ETrue;
        iControlsHidden = EFalse;
        UpdateControlsVisibility();
        PositionPlaylist();
        iView->SetPlaylistVisible(ETrue);
    }

    void PositionPlaylist()
    {
        if (!iPaneOnStack)
            return;
        const TRect work = ClientRect();
        const TInt y = Max(work.iTl.iY,
            Min(work.iBr.iY - CPlaylistPane::PanelHeight, iView->Position().iY));
        const TPoint position(work.iBr.iX - CPlaylistPane::PanelWidth, y);
        if (position != iPlaylist->Position())
            iPlaylist->SetPosition(position);
    }

    void AddQueueItemL()
    {
        if (iDraft->Count() >= KMaxQueue)
            User::Leave(KErrOverflow);
        HideVideoForUiL();
        iMenuResume->Cancel();
        TFileName input(iDraftFolder);
        if (!input.Length())
            input.Copy(_L("C:\\"));
        TBool selected = EFalse;
        TRAPD(pickerError, selected = PickFileL(input));
        RequestVisibility(ETrue);
        ReleaseMenuHold();
        User::LeaveIfError(pickerError);
        if (!selected)
            return;
        cinema::AviFormat format;
        if (!ReadClipL(input, format))
            return;
        const TInt existing = FindQueueItem(*iDraft, input);
        if (existing < 0)
            iDraft->AppendL(input);
        const TInt selection = existing >= 0 ? existing : iDraft->Count() - 1;
        iDraftFolder.Copy(TParsePtrC(input).DriveAndPath());
        iPlaylist->RefreshL(selection, existing < 0 ? 1 : 0);
    }

    void AddQueueFolderL()
    {
        if (iDraft->Count() >= KMaxQueue)
            User::Leave(KErrOverflow);
        TFileName folder(iDraftFolder);
        if (!folder.Length())
            folder.Copy(_L("C:\\"));
        HideVideoForUiL();
        iMenuResume->Cancel();
        TBool selected = EFalse;
        TRAPD(pickerError, selected = (new(ELeave) CFolderPathDialog(folder))->ExecuteLD(R_CINEMA_FOLDER));
        RequestVisibility(ETrue);
        ReleaseMenuHold();
        User::LeaveIfError(pickerError);
        if (!selected)
            return;

        if (folder.Length() < 3 || folder[1] != ':' || folder[2] != '\\' ||
            folder.Locate('*') >= 0 || folder.Locate('?') >= 0 ||
            folder.Length() + 6 > folder.MaxLength())
            User::Leave(KErrBadName);
        if (folder[folder.Length() - 1] != '\\')
            folder.Append('\\');
        TFileName pattern(folder);
        pattern.Append(_L("*.avi"));
        CDir* files = 0;
        User::LeaveIfError(iEikonEnv->FsSession().GetDir(pattern, KEntryAttNormal, ESortByName, files));
        CleanupStack::PushL(files);
        const TInt before = iDraft->Count();
        TRAPD(addError, AppendFolderClipsL(folder, *files));
        CleanupStack::PopAndDestroy();
        const TInt added = iDraft->Count() - before;
        iDraftFolder.Copy(folder);
        if (added)
            iPlaylist->RefreshL(before, added);
        User::LeaveIfError(addError);
        TBuf<48> message;
        message.AppendNum(added);
        message.Append(added == 1 ? _L(" clip added") : _L(" clips added"));
        if (iDraft->Count() == KMaxQueue)
            message.Append(_L(" (playlist full)"));
        iEikonEnv->InfoMsg(message);
    }

    void AppendFolderClipsL(const TDesC& aFolder, const CDir& aFiles)
    {
        for (TInt i = 0; i < aFiles.Count() && iDraft->Count() < KMaxQueue; ++i)
        {
            TFileName file(aFolder);
            const TDesC& name = aFiles[i].iName;
            if (name.Length() > file.MaxLength() - file.Length())
                continue;
            file.Append(name);
            if (FindQueueItem(*iDraft, file) >= 0)
                continue;
            cinema::AviFormat format;
            TBool supported = EFalse;
            TRAPD(error, supported = ReadClipL(file, format, ETrue));
            if (error == KErrNoMemory)
                User::Leave(error);
            if (error == KErrNone && supported)
                iDraft->AppendL(file);
        }
    }

    void RemoveQueueItemL()
    {
        const TInt selected = iPlaylist->Selected();
        if (selected < 0 || selected >= iDraft->Count())
            return;
        iDraft->Delete(selected);
        iDraftCurrent = FindQueueItem(*iDraft, iInput);
        const TInt selection = Min(selected, iDraft->Count() - 1);
        iPlaylist->RefreshL(selection, -1);
    }

    void PlaySelectedDraftItemL()
    {
        const TInt row = iPlaylist->Selected();
        if (row < 0 || row >= iDraft->Count())
            return;
        const TInt saved = FindQueueItem(iDraft->At(row));
        if (saved < 0)
            iEikonEnv->InfoMsg(_L("Press OK to save this clip first"));
        else
            ScheduleQueuePlay(saved);
    }

    void CommitDraftL()
    {
        CArrayFixFlat<TFileName>* replacement = new(ELeave) CArrayFixFlat<TFileName>(8);
        CleanupStack::PushL(replacement);
        for (TInt i = 0; i < iDraft->Count(); ++i)
            replacement->AppendL(iDraft->At(i));
        const TInt selected = iDraft->Count() ? Max(0, Min(iPlaylist->Selected(), iDraft->Count() - 1)) : -1;
        SaveQueueL(*replacement, selected, iDraftFolder);
        CleanupStack::Pop();
        delete iQueue;
        iQueue = replacement;
        iQueueSelection = selected;
        iQueueCurrent = FindQueueItem(iInput);
        iLastFolder.Copy(iDraftFolder);
        ClosePlaylist();
    }

    void PlayQueueL(TInt aIndex)
    {
        if (aIndex < 0 || aIndex >= iQueue->Count())
            return;
        const TFileName path(iQueue->At(aIndex));
        OpenFileL(path);
    }

    void ScheduleQueuePlay(TInt aIndex)
    {
        iQueuePlay->Cancel();
        iPendingQueuePath.Copy(iQueue->At(aIndex));
        Trace(iTrace, _L8("playlist_play_requested"), aIndex);
        // Opening can refresh or remove the playlist control. Let EIKON
        // finish dispatching its Enter or double-click event before that.
        iQueuePlay->Start(TCallBack(PlayPendingQueueItem, this));
    }

    static TInt PlayPendingQueueItem(TAny* aContext)
    {
        static_cast<CCinemaUi*>(aContext)->OpenPendingQueueItem();
        return 0;
    }

    void OpenPendingQueueItem()
    {
        Trace(iTrace, _L8("playlist_open"));
        TRAPD(error, OpenFileL(iPendingQueuePath));
        Trace(iTrace, _L8("playlist_open_status"), error);
        if (error != KErrNone)
            iEikonEnv->HandleError(error);
    }

    void StepQueueL(TInt aDirection)
    {
        const TInt count = iQueue->Count();
        if (!count)
            return;
        const TInt from = QueuePosition();
        const TInt next = from < 0 ? (aDirection < 0 ? count - 1 : 0) :
            (from + aDirection + count) % count;
        ScheduleQueuePlay(next);
    }

    void QueuePathsL(TFileName& aPath, TFileName& aTemp)
    {
        TFileName image;
        Dll::FileName(image);
        const TPtrC dir = TParsePtrC(image).DriveAndPath();
        if (dir.Length() + 15 > aPath.MaxLength())
            User::Leave(KErrOverflow);
        aPath.Copy(dir);
        aPath.Append(_L("CinemaQueue.dat"));
        aTemp.Copy(dir);
        aTemp.Append(_L("CinemaQueue.tmp"));
    }

    static TUint16 ReadWordL(RFile& aFile)
    {
        TPckgBuf<TUint16> word;
        User::LeaveIfError(aFile.Read(word));
        if (word.Length() != sizeof(TUint16))
            User::Leave(KErrCorrupt);
        return word();
    }

    static void WriteWordL(RFile& aFile, TUint16 aValue)
    {
        TPckgBuf<TUint16> word(aValue);
        User::LeaveIfError(aFile.Write(word));
    }

    static void ReadPathL(RFile& aFile, TFileName& aPath)
    {
        const TInt length = ReadWordL(aFile);
        if (length > aPath.MaxLength())
            User::Leave(KErrCorrupt);
        aPath.SetLength(length);
        if (!length)
            return;
        TPtr8 bytes(reinterpret_cast<TUint8*>(&aPath[0]), 0, aPath.Size());
        User::LeaveIfError(aFile.Read(bytes));
        if (bytes.Length() != aPath.Size())
            User::Leave(KErrCorrupt);
    }

    static void WritePathL(RFile& aFile, const TDesC& aPath)
    {
        WriteWordL(aFile, aPath.Length());
        User::LeaveIfError(aFile.Write(TPtrC8(reinterpret_cast<const TUint8*>(aPath.Ptr()), aPath.Size())));
    }

    void SettingsPaths(TFileName& aPath, TFileName& aTemp)
    {
        TFileName image;
        Dll::FileName(image);
        const TPtrC directory = TParsePtrC(image).DriveAndPath();
        if (directory.Length() + 15 > aPath.MaxLength())
            User::Leave(KErrOverflow);
        aPath.Copy(directory);
        aPath.Append(_L("CinemaPrefs.dat"));
        aTemp.Copy(directory);
        aTemp.Append(_L("CinemaPrefs.tmp"));
    }

    void RestoreSettingsL()
    {
        TFileName path, temp;
        SettingsPaths(path, temp);
        RFile file;
        User::LeaveIfError(file.Open(iEikonEnv->FsSession(), path, EFileRead));
        CleanupClosePushL(file);
        const TInt version = ReadWordL(file);
        if (version != 1 && version != 2)
            User::Leave(KErrCorrupt);
        const TInt volume = ReadWordL(file);
        const TInt unmuted = ReadWordL(file);
        const TInt zoom = ReadWordL(file);
        const TInt returnZoom = ReadWordL(file);
        const TInt x = ReadWordL(file);
        const TInt y = ReadWordL(file);
        const TInt loop = ReadWordL(file);
        const TInt alwaysOnTop = version == 2 ? ReadWordL(file) : 0;
        const TInt debugLogs = version == 2 ? ReadWordL(file) : 0;
        if (alwaysOnTop > 1 || debugLogs > 1 || volume > 100 || unmuted < 1 || unmuted > 100 ||
            zoom > cinema::EFastFull || returnZoom >= cinema::EFastFull || loop > 1)
            User::Leave(KErrCorrupt);
        CleanupStack::PopAndDestroy();
        SetDebugLogs(debugLogs);
        Options().iAlwaysOnTop = alwaysOnTop;
        SetVolume(volume);
        iUnmutedVolume = unmuted;
        iPreferredZoom = zoom;
        iReturnZoom = returnZoom;
        iLoop = loop;
        iView->SetLoop(iLoop);
        Options().iZoom = zoom;
        iView->RestorePosition(TPoint(x, y));
    }

    void SaveSettingsL()
    {
        TFileName path, temp;
        SettingsPaths(path, temp);
        RFs& fs = iEikonEnv->FsSession();
        RFile file;
        User::LeaveIfError(file.Replace(fs, temp, EFileWrite));
        CleanupClosePushL(file);
        RecordTapZoom();
        WriteWordL(file, 2);
        WriteWordL(file, Options().iVolume);
        WriteWordL(file, iUnmutedVolume);
        WriteWordL(file, iPreferredZoom);
        WriteWordL(file, iReturnZoom);
        WriteWordL(file, iView->Position().iX);
        WriteWordL(file, iView->Position().iY);
        WriteWordL(file, iLoop);
        WriteWordL(file, Options().iAlwaysOnTop);
        WriteWordL(file, Options().iDebugLogs);
        User::LeaveIfError(file.Flush());
        CleanupStack::PopAndDestroy();
        User::LeaveIfError(fs.Replace(temp, path));
    }

    void RestoreQueueL()
    {
        TFileName path, temp;
        QueuePathsL(path, temp);
        RFile file;
        const TInt result = file.Open(iEikonEnv->FsSession(), path, EFileRead);
        if (result == KErrNotFound)
            return;
        User::LeaveIfError(result);
        CleanupClosePushL(file);
        if (ReadWordL(file) != KQueueVersion)
            User::Leave(KErrCorrupt);
        const TInt count = ReadWordL(file);
        const TInt selected = ReadWordL(file);
        if (count > KMaxQueue || selected > count)
            User::Leave(KErrCorrupt);
        TFileName folder, item;
        ReadPathL(file, folder);
        for (TInt i = 0; i < count; ++i)
        {
            ReadPathL(file, item);
            if (item.Length() < 3 || item[1] != ':' ||
                TParsePtrC(item).Ext().CompareF(KAviExtension) != 0)
                User::Leave(KErrCorrupt);
            iQueue->AppendL(item);
        }
        iQueueSelection = selected - 1;
        iLastFolder.Copy(folder);
        CleanupStack::PopAndDestroy();
    }

    void SaveQueueL(const CArrayFixFlat<TFileName>& aQueue, TInt aSelection, const TDesC& aFolder)
    {
        TFileName path, temp;
        QueuePathsL(path, temp);
        RFs& fs = iEikonEnv->FsSession();
        RFile file;
        User::LeaveIfError(file.Replace(fs, temp, EFileWrite));
        CleanupClosePushL(file);
        WriteWordL(file, KQueueVersion);
        WriteWordL(file, aQueue.Count());
        WriteWordL(file, aSelection + 1);
        WritePathL(file, aFolder);
        for (TInt i = 0; i < aQueue.Count(); ++i)
            WritePathL(file, aQueue.At(i));
        User::LeaveIfError(file.Flush());
        CleanupStack::PopAndDestroy();
        User::LeaveIfError(fs.Replace(temp, path));
    }

    void SaveQueue()
    {
        TRAPD(result, SaveQueueL(*iQueue, iQueueSelection, iLastFolder));
        if (result != KErrNone)
            Trace(iTrace, _L8("playlist_save_error"), result);
    }

    TBool PickFileL(TFileName& aInput)
    {
        CEikFileOpenDialog* dialog = new(ELeave) CEikFileOpenDialog(&aInput);
        return dialog->ExecuteLD(R_EIK_DIALOG_FILE_OPEN);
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
        Trace(iTrace, _L8("file_picker"));
        if (PickFileL(input))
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

    TBool ReadClipL(const TDesC& aPath, cinema::AviFormat& aFormat, TBool aQuiet = EFalse)
    {
        const TParsePtrC selected(aPath);
        if (selected.Ext().CompareF(KAviExtension) != 0)
        {
            if (!aQuiet)
                iEikonEnv->InfoMsg(_L("Choose an AVI file"));
            return EFalse;
        }
        Trace(iTrace, _L8("open_input"));
        RFile file;
        User::LeaveIfError(file.Open(iEikonEnv->FsSession(), aPath, EFileRead | EFileShareReadersOnly));
        CleanupClosePushL(file);
        TInt length;
        User::LeaveIfError(file.Size(length));
        if (length < 0)
            User::Leave(KErrCorrupt);
        cinema::AviHeaderSource source(file, length);
        cinema::AviReader reader;
        Trace(iTrace, _L8("inspect_input"));
        const cinema::AviResult result = reader.Open(source);
        Trace(iTrace, _L8("inspect_result"), result);
        Trace(iTrace, _L8("close_input"));
        CleanupStack::PopAndDestroy(); // file
        Trace(iTrace, _L8("input_closed"));
        if (result != cinema::AviOk)
        {
            if (!aQuiet)
                iEikonEnv->InfoMsg(_L("Use Cinepak, MS Video 1 or PNT AVI with 8 kHz mono PCM"));
            return EFalse;
        }
        cinema::PlaybackClock clock;
        if (!clock.Reset(reader.Format()))
        {
            if (!aQuiet)
                iEikonEnv->InfoMsg(_L("AVI needs compatible timing and dimensions up to 320x240"));
            return EFalse;
        }
        aFormat = reader.Format();
        return ETrue;
    }

    void OpenFileL(const TDesC& aPath)
    {
        iQueuePlay->Cancel();
        cinema::AviFormat format;
        if (!ReadClipL(aPath, format))
            return;
        if (iProcess->IsActive())
            HideVideoForUiL();
        const TParsePtrC selected(aPath);
        if (iProcess->IsActive())
            iProcess->Stop();
        Trace(iTrace, _L8("store_input_path"));
        iInput.Copy(aPath);
        iQueueCurrent = FindQueueItem(iInput);
        if (iQueueCurrent >= 0)
            iQueueSelection = iQueueCurrent;
        if (iPaneOnStack)
        {
            iDraftCurrent = FindQueueItem(*iDraft, iInput);
            iPlaylist->RefreshL(iPlaylist->Selected(), 0);
        }
        iLastFolder.Copy(selected.DriveAndPath());
        SaveQueue();
        Trace(iTrace, _L8("display_metadata"));
        iView->SetClip(selected.NameAndExt(), format, iTrace);
        Trace(iTrace, _L8("metadata_ready"));
        Start();
    }

    void Start()
    {
        iMenuResume->Cancel();
        Options().iMenuHold = Options().iMenuApplied = cinema::EMenuClosed;
        Options().iPauseRequested = EFalse;
        Options().iPaused = EFalse;
        Options().iStopRequested = EFalse;
        Options().iPlayedSamples = 0;
        Options().iSeekTarget = 0;
        Options().iSeekRequest = Options().iSeekApplied = 0;
        Options().iVisibilityRequest = 0;
        Options().iVisibilityApplied = 0;
        RecordTapZoom();
        ApplyZoom(iPreferredZoom <= cinema::EDouble && !iView->CanZoom(iPreferredZoom) ?
            cinema::EHalf : iPreferredZoom);
        iView->RestoreCanvasOrigin();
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

    enum { KMaxQueue = 64, KQueueVersion = 1 };
    CPlayerProcess* iProcess;
    CPlaylistPane* iPlaylist;
    CArrayFixFlat<TFileName>* iQueue;
    CArrayFixFlat<TFileName>* iDraft;
    TInt iDraftCurrent;
    TFileName iDraftFolder;
    TInt iQueueSelection, iQueueCurrent;
    TBool iPaneOnStack;
    CPeriodic* iMenuResume;
    CIdle* iQueuePlay;
    TFileName iPendingQueuePath;
    CPeriodic* iRefresh;
    TInt iUnmutedVolume, iPreferredZoom, iReturnZoom;
    TBool iLoop, iControlsHidden, iWasForeground;
    TUint iCanvasActivation;
    TUint iLastTapZoom;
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
