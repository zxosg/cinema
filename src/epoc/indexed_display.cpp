#include "indexed_display.h"
#include "indexed_scale.h"
#include <e32svr.h>

namespace cinema
{
class CWritableIndexedBitmap : public CWsBitmap
{
public:
    explicit CWritableIndexedBitmap(RWsSession& aWs) : CWsBitmap(aWs) {}

    TBool WriteDoubled(const TUint8* aData, TUint aStride, const TSize& aSize,
                       TInt aRowBytes, const TUint16* aPairs)
    {
        const TInt width = aSize.iWidth * 2;
        if (aRowBytes < width || (aRowBytes & 1))
            return EFalse;

        // R5 exposes these locks to bitmap subclasses. Keep the address
        // inside the lock and perform no server calls while holding it.
        LockHeap(ETrue);
        TUint8* base = reinterpret_cast<TUint8*>(DataAddress());
        if (!base)
        {
            UnlockHeap(ETrue);
            return EFalse;
        }
        for (TInt y = 0; y < aSize.iHeight; ++y)
        {
            TUint8* row = base + 2 * y * aRowBytes;
            DoubleIndexedRow(aData + static_cast<TUint>(y) * aStride,
                             reinterpret_cast<TUint16*>(row), aSize.iWidth, aPairs);
            if (aRowBytes > width)
                Mem::FillZ(row + width, aRowBytes - width);
            Mem::Copy(row + aRowBytes, row, aRowBytes);
        }
        UnlockHeap(ETrue);
        return ETrue;
    }
};

CIndexedDisplay::CIndexedDisplay(const TSize& aSize)
    : CActive(EPriorityLow), iGroup(0), iWindow(0), iBorderWindow(0), iScreen(0), iGc(0), iBitmap(0), iRow(0),
      iColumns(0), iRows(0), iRowBytes(0), iDirectDoubleUploads(0), iPartialPresents(0), iUnchangedPresents(0),
      iSize(aSize), iOrigin(0, 0), iPanelAnchor(0, 0), iVerifiedLcd(0),
      iDirectLcdFrames(0), iLcdVerificationFailures(0), iZoom(0), iViewOptions(0),
      iAppliedZoom(ENative), iPreviousZoom(ENative), iDragging(EFalse), iDocked(EFalse), iUndockedDouble(EFalse), iConnected(EFalse), iGroupOpen(EFalse), iWindowOpen(EFalse),
      iBorderWindowOpen(EFalse), iBlackBorders(EFalse), iBordersVisible(EFalse),
      iHasFrame(EFalse), iNeedsFullPresent(ETrue), iVideoVisible(ETrue)
{
}

CIndexedDisplay* CIndexedDisplay::NewL(const TSize& aSize, TSetupTrace aTrace,
                                        TAny* aContext, volatile TInt* aZoom)
{
    CIndexedDisplay* display = new(ELeave) CIndexedDisplay(aSize);
    CleanupStack::PushL(display);
    display->ConstructL(aTrace, aContext, aZoom);
    CleanupStack::Pop();
    return display;
}

void CIndexedDisplay::ConstructL(TSetupTrace aTrace, TAny* aContext, volatile TInt* aZoom)
{
    if (iSize.iWidth <= 0 || iSize.iHeight <= 0)
        User::Leave(KErrArgument);

    if (aTrace)
        aTrace(aContext, _L8("ws_connect"));
    User::LeaveIfError(iWs.Connect());
    iConnected = ETrue;
    if (aTrace)
        aTrace(aContext, _L8("screen_construct"));
    iScreen = new(ELeave) CWsScreenDevice(iWs);
    User::LeaveIfError(iScreen->Construct());
    iScreenSize = iScreen->SizeInPixels();
    const TSize screenSize = iScreenSize;
    iDrawSize = iSize;
    iZoom = aZoom;
    if ((!iZoom && iScreen->DisplayMode() != EColor256) || iSize.iWidth > screenSize.iWidth ||
        iSize.iHeight > screenSize.iHeight)
        User::Leave(KErrNotSupported);

    if (iZoom)
    {
        // Position the worker's video window beside the EIKON controls.
        if (iSize.iWidth > screenSize.iWidth / 2)
            User::Leave(KErrNotSupported);
        iOrigin = TPoint(Min(KControlPanelWidth + 8, screenSize.iWidth - iSize.iWidth), 8);
    }

    // R5 window client handles bind to the session's command buffer.
    // Construct the wrappers only after Connect has established the buffer.
    if (aTrace)
        aTrace(aContext, _L8("window_group_connect"));
    iGroup = new(ELeave) RWindowGroup(iWs);
    User::LeaveIfError(iGroup->Construct(1, EFalse));
    iGroupOpen = ETrue;
    if (iZoom)
    {
        iBorderWindow = new(ELeave) RBlankWindow(iWs);
        User::LeaveIfError(iBorderWindow->Construct(*iGroup, 3));
        iBorderWindowOpen = ETrue;
        iBorderWindow->SetColor(TRgb(0, 0, 0));
        iBorderWindow->SetExtent(TPoint(0, 0), screenSize);
        iBorderWindow->SetVisible(EFalse);
        iBorderWindow->Activate();
    }
    if (aTrace)
        aTrace(aContext, _L8("window_construct"));
    iWindow = new(ELeave) RBackedUpWindow(iWs);
    User::LeaveIfError(iWindow->Construct(*iGroup, EColor256, 2));
    iWindowOpen = ETrue;
    if (aTrace)
        aTrace(aContext, _L8("window_activate"));
    User::LeaveIfError(iWindow->SetExtentErr(iOrigin, iSize));
    iWindow->MaintainBackup();
    iWindow->Activate();
    if (iBorderWindowOpen)
        iWindow->SetOrdinalPosition(0);
    if (iZoom)
    {
        iGroup->EnableScreenChangeEvents();
        iWindow->PointerFilter(EPointerFilterDrag, 0);
        iWindow->SetPointerGrab(ETrue);
        CActiveScheduler::Add(this);
        iWs.EventReady(&iStatus);
        SetActive();
    }
    iGroup->SetOrdinalPosition(0);
    if (aTrace)
        aTrace(aContext, _L8("graphics_context"));
    User::LeaveIfError(iScreen->CreateContext(iGc));

    if (aTrace)
        aTrace(aContext, _L8("bitmap_create"));
    iBitmap = new(ELeave) CWritableIndexedBitmap(iWs);
    User::LeaveIfError(iBitmap->Create(iSize, EColor256));
    iRowBytes = CFbsBitmap::ScanLineLength(iSize.iWidth, EColor256);
    const TInt capacity = CFbsBitmap::ScanLineLength(
        iZoom ? screenSize.iWidth : iSize.iWidth, EColor256);
    if (iRowBytes < iSize.iWidth || capacity < iRowBytes ||
        (iZoom && (screenSize.iWidth > 65535 || screenSize.iHeight > 65535)))
        User::Leave(KErrCorrupt);
    iRow = static_cast<TUint8*>(User::AllocL(capacity));
    Mem::FillZ(iRow, capacity);
    if (iZoom)
    {
        iColumns = new(ELeave) TUint16[screenSize.iWidth];
        iRows = new(ELeave) TUint16[screenSize.iHeight];
        for (TInt color = 0; color < 256; ++color)
            iPairs[color] = color * 257; // Both bytes have the same index.
    }
    iWs.Flush();

    // Quantize each component to four bits and map the midpoint of each
    // bucket to the fixed R5 system palette once, during construction.
    if (aTrace)
        aTrace(aContext, _L8("palette_lookup"));
    CPalette* palette = CPalette::NewDefaultL(EColor256);
    CleanupStack::PushL(palette);
    for (TInt index = 0; index < PaletteEntries; ++index)
    {
        const TInt red = ((index >> 8) & 15) * 16 + 8;
        const TInt green = ((index >> 4) & 15) * 16 + 8;
        const TInt blue = (index & 15) * 16 + 8;
        iPaletteIndex[index] = palette->NearestIndex(TRgb(red, green, blue));
    }
    CleanupStack::PopAndDestroy();
}

CIndexedDisplay::~CIndexedDisplay()
{
    Cancel();
    if (iWindowOpen)
        SetVideoVisible(EFalse);
    delete[] iRows;
    delete[] iColumns;
    User::Free(iRow);
    delete iBitmap;
    delete iGc;
    if (iWindowOpen)
        iWindow->Close();
    delete iWindow;
    if (iBorderWindowOpen)
        iBorderWindow->Close();
    delete iBorderWindow;
    if (iGroupOpen)
        iGroup->Close();
    delete iGroup;
    delete iScreen;
    if (iConnected)
        iWs.Close();
}

TBool CIndexedDisplay::ValidSpan(const TUint8* aData, TUint aBytes, TUint aStride,
                                 TUint aRowBytes) const
{
    const TUint lastRow = iSize.iHeight - 1;
    return aData && aStride >= aRowBytes && aBytes >= aRowBytes &&
        lastRow <= (aBytes - aRowBytes) / aStride;
}

TBool CIndexedDisplay::UploadDoubleDirect(const TUint8* aData, TUint aStride)
{
    if (!iBitmap->WriteDoubled(aData, aStride, iSize, iRowBytes, iPairs))
        return EFalse;
    ++iDirectDoubleUploads;
    return ETrue;
}

TInt CIndexedDisplay::UploadIndexed(const TUint8* aData, TUint aBytes, TUint aStride)
{
    const TUint width = iSize.iWidth;
    if (!ValidSpan(aData, aBytes, aStride, width))
        return KErrArgument;
    const TInt error = ApplyZoom();
    if (error != KErrNone)
        return error;

    TPtr8 row(iRow, iRowBytes, iRowBytes);
    if (iDrawSize == iSize)
    {
        for (TInt y = 0; y < iSize.iHeight; ++y)
        {
            Mem::Copy(iRow, aData + static_cast<TUint>(y) * aStride, width);
            iBitmap->SetScanLine(row, y);
        }
    }
    else if (iDrawSize.iWidth == iSize.iWidth * 2 &&
             iDrawSize.iHeight == iSize.iHeight * 2)
    {
        if (!UploadDoubleDirect(aData, aStride))
        {
            for (TInt y = 0; y < iSize.iHeight; ++y)
            {
                DoubleIndexedRow(aData + static_cast<TUint>(y) * aStride,
                                 reinterpret_cast<TUint16*>(iRow), width, iPairs);
                iBitmap->SetScanLine(row, 2 * y);
                iBitmap->SetScanLine(row, 2 * y + 1);
            }
        }
    }
    else if (iAppliedZoom == EHalf)
    {
        for (TInt y = 0; y < iDrawSize.iHeight; ++y)
        {
            HalfIndexedRow(aData + static_cast<TUint>(2 * y) * aStride,
                           iRow, iDrawSize.iWidth);
            iBitmap->SetScanLine(row, y);
        }
    }
    else
    {
        TInt previous = -1;
        for (TInt y = 0; y < iDrawSize.iHeight; ++y)
        {
            const TInt sourceY = iRows[y];
            if (sourceY != previous)
            {
                MapIndexedRow(aData + static_cast<TUint>(sourceY) * aStride, iRow,
                              iDrawSize.iWidth, iColumns);
                previous = sourceY;
            }
            iBitmap->SetScanLine(row, y);
        }
    }
    iHasFrame = ETrue;
    return KErrNone;
}

TInt CIndexedDisplay::UploadRgb24(const TUint8* aData, TUint aBytes, TUint aStride)
{
    if (iZoom)
        return KErrNotSupported;
    if (!ValidSpan(aData, aBytes, aStride, 3U * static_cast<TUint>(iSize.iWidth)))
        return KErrArgument;

    TPtr8 row(iRow, iRowBytes, iRowBytes);
    for (TInt y = 0; y < iSize.iHeight; ++y)
    {
        const TUint8* source = aData + static_cast<TUint>(y) * aStride;
        for (TInt x = 0; x < iSize.iWidth; ++x)
        {
            const TUint index = ((source[0] & 0xf0) << 4) |
                                (source[1] & 0xf0) | (source[2] >> 4);
            row[x] = iPaletteIndex[index];
            source += 3;
        }
        iBitmap->SetScanLine(row, y);
    }
    iHasFrame = ETrue;
    return KErrNone;
}

void CIndexedDisplay::ClampOrigin()
{
    const TInt maxX = iScreenSize.iWidth - iDrawSize.iWidth;
    const TInt maxY = iScreenSize.iHeight - iDrawSize.iHeight;
    if (iOrigin.iX < 0) iOrigin.iX = 0;
    if (iOrigin.iY < 0) iOrigin.iY = 0;
    if (iOrigin.iX > maxX) iOrigin.iX = maxX;
    if (iOrigin.iY > maxY) iOrigin.iY = maxY;
}

TInt CIndexedDisplay::ApplyZoom()
{
    if (!iZoom)
        return KErrNone;
    const TInt mode = *iZoom;
    const TBool undock = mode == EDouble && iViewOptions && iViewOptions->iUndockDouble;
    if (mode == iAppliedZoom && undock == iUndockedDouble)
        return KErrNone;
    TSize size = iSize;
    switch (mode)
    {
    case EHalf:
        size = TSize(iSize.iWidth / 2, iSize.iHeight / 2);
        break;
    case ENative:
        break;
    case EDouble:
        size = TSize(iSize.iWidth * 2, iSize.iHeight * 2);
        break;
    case EFastFull:
    case EFull:
        size.iWidth = iScreenSize.iWidth;
        size.iHeight = size.iWidth * iSize.iHeight / iSize.iWidth;
        if (size.iHeight > iScreenSize.iHeight)
        {
            size.iHeight = iScreenSize.iHeight;
            size.iWidth = size.iHeight * iSize.iWidth / iSize.iHeight;
        }
        break;
    default:
        return KErrArgument;
    }
    if (size.iWidth <= 0 || size.iHeight <= 0 ||
        size.iWidth > iScreenSize.iWidth || size.iHeight > iScreenSize.iHeight)
        return KErrNotSupported;

    CWritableIndexedBitmap* resized = 0;
    if (size != iDrawSize)
    {
        resized = new CWritableIndexedBitmap(iWs);
        if (!resized)
            return KErrNoMemory;
        const TInt result = resized->Create(size, EColor256);
        if (result != KErrNone)
        {
            delete resized;
            return result;
        }
    }

    const TPoint oldOrigin = iOrigin;
    const TSize oldSize = iDrawSize;
    iDrawSize = size;
    if (mode == EFull || mode == EFastFull || undock)
        iOrigin = TPoint((iScreenSize.iWidth - size.iWidth) / 2,
                         (iScreenSize.iHeight - size.iHeight) / 2);
    else if (iDocked)
        DockOrigin();
    else if (iAppliedZoom == EFull || iAppliedZoom == EFastFull || iAppliedZoom == EDouble)
        iOrigin = TPoint(Min(KControlPanelWidth + 8, iScreenSize.iWidth - size.iWidth), 8);
    ClampOrigin();
    const TInt error = iWindow->SetExtentErr(iOrigin, iDrawSize);
    if (error != KErrNone)
    {
        delete resized;
        iOrigin = oldOrigin;
        iDrawSize = oldSize;
        return error;
    }
    if (resized)
    {
        // Flush any queued blit before releasing the old bitmap handle.
        iWs.Flush();
        delete iBitmap;
        iBitmap = resized;
        iRowBytes = CFbsBitmap::ScanLineLength(size.iWidth, EColor256);
        Mem::FillZ(iRow, iRowBytes);
        if (mode == EFull || mode == EFastFull)
        {
            MakeNearestMap(iSize.iWidth, size.iWidth, iColumns);
            MakeNearestMap(iSize.iHeight, size.iHeight, iRows);
        }
    }
    if (iAppliedZoom != EFull && iAppliedZoom != EFastFull && iAppliedZoom != EDouble)
        iPreviousZoom = iAppliedZoom;
    iAppliedZoom = mode;
    iUndockedDouble = undock;
    UpdateBlackBorders();
    iVerifiedLcd = 0;
    iNeedsFullPresent = ETrue;
    return KErrNone;
}

void CIndexedDisplay::RunL()
{
    if (iStatus.Int() != KErrNone)
        return;
    TWsEvent event;
    iWs.GetEvent(event);
    if (event.Type() == EEventScreenDeviceChanged)
    {
        iVerifiedLcd = 0;
        iNeedsFullPresent = ETrue;
    }
    if (event.Type() == EEventPointer)
    {
        const TPointerEvent& pointer = *event.Pointer();
        if (pointer.iType == TPointerEvent::EButton1Down)
        {
            if (iAppliedZoom == EFull || iAppliedZoom == EFastFull || iUndockedDouble ||
                (iAppliedZoom == EDouble && iDrawSize == iScreenSize))
            {
                *iZoom = iPreviousZoom;
                if (iViewOptions)
                {
                    iViewOptions->iTapZoom = iPreviousZoom;
                    iViewOptions->iTapZoomRevision = iViewOptions->iTapZoomRevision + 1;
                }
            }
            else
            {
                iDragging = ETrue;
                iPointerDown = pointer.iParentPosition;
                iDragStart = iDocked ? iPanelAnchor : iOrigin;
            }
        }
        else if (pointer.iType == TPointerEvent::EDrag && iDragging)
        {
            const TPoint target = iDragStart + (pointer.iParentPosition - iPointerDown);
            if (iViewOptions)
            {
                const TUint x = Max(0, Min(iScreenSize.iWidth, target.iX));
                const TUint y = Max(0, Min(iScreenSize.iHeight, target.iY));
                iViewOptions->iCanvasDragAnchor = x | (y << 16);
                iViewOptions->iCanvasDragRevision = iViewOptions->iCanvasDragRevision + 1;
            }
            else
            {
                iOrigin = target;
                ClampOrigin();
                iWindow->SetPosition(iOrigin);
                iWs.Flush();
            }
        }
        else if (pointer.iType == TPointerEvent::EButton1Up)
            iDragging = EFalse;
    }
    iWs.EventReady(&iStatus);
    SetActive();
}

void CIndexedDisplay::DoCancel()
{
    iWs.EventReadyCancel();
}

void CIndexedDisplay::DockOrigin()
{
    iOrigin = TPoint(iPanelAnchor.iX, iPanelAnchor.iY - iDrawSize.iHeight);
}

void CIndexedDisplay::SetPanelAnchor(TViewOptions& aOptions)
{
    iViewOptions = &aOptions;
    const TUint value = aOptions.iPanelAnchor;
    const TPoint anchor(value & 0xffff, value >> 16);
    if (iDocked && anchor == iPanelAnchor)
        return;

    iDocked = ETrue;
    iPanelAnchor = anchor;
    if (iAppliedZoom == EFull || iAppliedZoom == EFastFull || iUndockedDouble)
        return;
    DockOrigin();
    ClampOrigin();
    iWindow->SetPosition(iOrigin);
    iWs.Flush();
}

void CIndexedDisplay::UpdateBlackBorders()
{
    if (!iBorderWindowOpen)
        return;

    const TBool visible = iBlackBorders && iVideoVisible &&
        (iAppliedZoom == EFull || iAppliedZoom == EFastFull || iUndockedDouble) &&
        iDrawSize != iScreenSize;
    if (visible == iBordersVisible)
        return;

    iBorderWindow->SetVisible(visible);
    iBordersVisible = visible;
}

void CIndexedDisplay::SetBlackBorders(TBool aEnabled)
{
    if (iBlackBorders == aEnabled)
        return;
    iBlackBorders = aEnabled;
    UpdateBlackBorders();
    iWs.Flush();
}

void CIndexedDisplay::SetVideoVisible(TBool aVisible)
{
    if (iVideoVisible == aVisible)
        return;
    iVideoVisible = aVisible;
    iVerifiedLcd = 0;
    iNeedsFullPresent = ETrue;
    if (aVisible)
        iGroup->SetOrdinalPosition(0);
    iWindow->SetVisible(aVisible);
    UpdateBlackBorders();
    iWs.Flush();
    // A synchronous server request orders the visibility change before the
    // worker acknowledges it to the UI.
    iWs.GetFocusWindowGroup();
}

TInt CIndexedDisplay::Present()
{
    if (!iHasFrame)
        return KErrNotReady;
    iGc->Activate(*iWindow);
    iGc->BitBlt(TPoint(0, 0), iBitmap);
    iGc->Deactivate();
    iWindow->UpdateScreen();
    iWs.Flush();
    iNeedsFullPresent = EFalse;
    return KErrNone;
}

TInt CIndexedDisplay::PresentIndexedFallback(const TUint8* aData, TUint aBytes,
                                            TUint aStride)
{
    const TInt error = UploadIndexed(aData, aBytes, aStride);
    return error == KErrNone ? Present() : error;
}

TBool CIndexedDisplay::HasFocusGroup(TInt aGroup)
{
    return aGroup > 0 && iWs.GetFocusWindowGroup() == aGroup;
}

TBool CIndexedDisplay::CanWriteLcd(const TViewOptions& aOptions)
{
    return !(aOptions.iVisibilityRequest & 1) && aOptions.iZoom == EFastFull &&
           iScreen->DisplayMode() == EColor256 &&
           HasFocusGroup(aOptions.iForegroundGroup);
}

TBool CIndexedDisplay::VerifyLcd(const TUint8* aBase, const TUint8* aData,
                                 TUint aStride) const
{
    // Compare a grid of native palette indices after a normal full blit.
    // Avoid accepting a uniformly coloured frame as evidence of pitch/offset.
    const TUint8 first = aData[20 * aStride + 20];
    TBool varied = EFalse;
    for (TInt y = 20; y < 240; y += 37)
    {
        for (TInt x = 20; x < 320; x += 41)
        {
            const TUint8 expected = aData[y * aStride + x];
            const TUint8* screen = aBase + 2 * y * 640 + 2 * x;
            if (screen[0] != expected || screen[1] != expected ||
                screen[640] != expected || screen[641] != expected)
                return EFalse;
            if (expected != first)
                varied = ETrue;
        }
    }
    return varied;
}

TInt CIndexedDisplay::PresentFastIndexed(const TUint8* aData, TUint aBytes,
                                         TUint aStride, TViewOptions& aOptions)
{
    if (!ValidSpan(aData, aBytes, aStride, iSize.iWidth))
        return KErrArgument;
    if (iSize != TSize(320, 240) || iScreenSize != TSize(640, 480))
        return PresentIndexedFallback(aData, aBytes, aStride);
    if (!CanWriteLcd(aOptions))
    {
        iVerifiedLcd = 0;
        return PresentIndexedFallback(aData, aBytes, aStride);
    }
    const TInt zoomError = ApplyZoom();
    if (zoomError != KErrNone)
        return zoomError;

    TPckgBuf<TScreenInfoV01> info;
    UserSvr::ScreenInfo(info);
    if (!info().iScreenAddressValid || !info().iScreenAddress ||
        info().iScreenSize != TSize(640, 480))
    {
        iVerifiedLcd = 0;
        return PresentIndexedFallback(aData, aBytes, aStride);
    }

    // EDOOM uses a 512-byte palette prefix on the original netBook.
    // A real Window Server reference frame must confirm it before we write.
    TUint8* base = static_cast<TUint8*>(info().iScreenAddress) + 512;
    if (reinterpret_cast<TUint>(base) & 1)
        return PresentIndexedFallback(aData, aBytes, aStride);
    if (base != iVerifiedLcd)
    {
        const TInt result = PresentIndexedFallback(aData, aBytes, aStride);
        if (result != KErrNone)
            return result;
        if (CanWriteLcd(aOptions) && VerifyLcd(base, aData, aStride))
            iVerifiedLcd = base;
        else
            ++iLcdVerificationFailures;
        return KErrNone;
    }

    if (!CanWriteLcd(aOptions))
    {
        iVerifiedLcd = 0;
        return PresentIndexedFallback(aData, aBytes, aStride);
    }
    for (TInt y = 0; y < 240; ++y)
    {
        TUint8* row = base + 2 * y * 640;
        DoubleIndexedRow(aData + y * aStride, reinterpret_cast<TUint16*>(row), 320, iPairs);
        Mem::Copy(row + 640, row, 640);
    }
    ++iDirectLcdFrames;
    iNeedsFullPresent = ETrue; // The Window Server backup is now stale.
    return KErrNone;
}

TBool CIndexedDisplay::SupportsDamage() const
{
    return !iNeedsFullPresent && iDrawSize.iWidth == 2 * iSize.iWidth &&
        iDrawSize.iHeight == 2 * iSize.iHeight;
}

TInt CIndexedDisplay::PresentDamage(const TRect* aRects, TInt aCount)
{
    if (!iHasFrame)
        return KErrNotReady;
    if (!SupportsDamage() || aCount < 0 || aCount > MaxDamageRects)
        return Present();
    if (!aCount)
    {
        ++iUnchangedPresents;
        return KErrNone;
    }
    if (!aRects)
        return KErrArgument;

    TRegionFix<MaxDamageRects> region;
    for (TInt i = 0; i < aCount; ++i)
    {
        const TRect& r = aRects[i];
        if (r.iTl.iX < 0 || r.iTl.iY < 0 || r.iBr.iX > iSize.iWidth ||
            r.iBr.iY > iSize.iHeight || r.Width() <= 0 || r.Height() <= 0)
            return KErrArgument;
        region.AddRect(TRect(2 * r.iTl.iX, 2 * r.iTl.iY, 2 * r.iBr.iX, 2 * r.iBr.iY));
    }
    if (region.CheckError())
        return Present();

    iGc->Activate(*iWindow);
    // Keep source and destination rectangles aligned in the scaled bitmap.
    for (TInt i = 0; i < aCount; ++i)
    {
        const TRect& r = aRects[i];
        const TRect scaled(2 * r.iTl.iX, 2 * r.iTl.iY, 2 * r.iBr.iX, 2 * r.iBr.iY);
        iGc->BitBlt(scaled.iTl, iBitmap, scaled);
    }
    iGc->Deactivate();
    iWindow->UpdateScreen(region);
    iWs.Flush();
    ++iPartialPresents;
    return KErrNone;
}

TRgb CIndexedDisplay::SampleOrigin()
{
    TRgb pixel;
    iScreen->GetPixel(pixel, iOrigin);
    return pixel;
}
}
