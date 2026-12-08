#include "indexed_display.h"
#include "indexed_scale.h"
#include "windowed_lcd_surface.h"
#include <e32svr.h>
#include <e32hal.h>

namespace cinema
{
static TBool WithinTapDistance(const TPoint& aDelta, TInt aLimit)
{
    return aDelta.iX >= -aLimit && aDelta.iX <= aLimit &&
        aDelta.iY >= -aLimit && aDelta.iY <= aLimit;
}

class CWritableIndexedBitmap : public CWsBitmap
{
public:
    explicit CWritableIndexedBitmap(RWsSession& aWs) : CWsBitmap(aWs) {}

    TBool WritePrepared(const TUint8* aData, TUint aStride, const TSize& aSize,
                        TInt aRowBytes, const TRect* aRects, TInt aCount)
    {
        LockHeap(ETrue);
        TUint8* base = reinterpret_cast<TUint8*>(DataAddress());
        if (base)
        {
            if (aCount < 0 && aStride == static_cast<TUint>(aSize.iWidth) && aRowBytes == aSize.iWidth)
                Mem::Copy(base, aData, aSize.iWidth * aSize.iHeight);
            else if (aCount < 0)
            {
                for (TInt y = 0; y < aSize.iHeight; ++y)
                    Mem::Copy(base + y * aRowBytes, aData + y * aStride, aSize.iWidth);
            }
            else
            {
                for (TInt i = 0; i < aCount; ++i)
                {
                    const TRect& r = aRects[i];
                    const TInt x = 2 * r.iTl.iX;
                    for (TInt y = 2 * r.iTl.iY; y < 2 * r.iBr.iY; ++y)
                        Mem::Copy(base + y * aRowBytes + x, aData + y * aStride + x, 2 * r.Width());
                }
            }
        }
        UnlockHeap(ETrue);
        return base != 0;
    }

    TBool WriteDoubled(const TUint8* aData, TUint aStride, const TSize& aSize,
                       TInt aRowBytes, const CIndexedDisplay& aDisplay)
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
            aDisplay.WriteDoubledRows(aData + static_cast<TUint>(y) * aStride, row,
                                      aSize.iWidth, aRowBytes);
            if (aRowBytes > width)
            {
                Mem::FillZ(row + width, aRowBytes - width);
                Mem::FillZ(row + aRowBytes + width, aRowBytes - width);
            }
        }
        UnlockHeap(ETrue);
        return ETrue;
    }
};

CIndexedDisplay::CIndexedDisplay(const TSize& aSize)
    : CActive(EPriorityLow), iGroup(0), iWindow(0), iBorderWindow(0), iScreen(0), iGc(0), iBitmap(0), iRow(0),
      iNativePatterns(EFalse),
      iColumns(0), iRows(0), iRowBytes(0), iDirectDoubleUploads(0), iPartialPresents(0), iUnchangedPresents(0),
      iPreparedCopyBytes(0), iPartialUploads(0), iUnchangedUploads(0), iSize(aSize), iOrigin(0, 0), iPanelAnchor(0, 0),
      iRestoreCanvasOrigin(0), iVerifiedLcd(0),
      iWindowedBase(0), iGeometryGeneration(0),
      iDirectLcdFrames(0), iLcdVerificationFailures(0), iDirectLcdBytes(0), iPartialLcdFrames(0),
      iZoom(0), iViewOptions(0),
      iMenuBehind(EFalse), iMenuPriority(0),
      iAppliedZoom(ENative), iPreviousZoom(ENative), iDragging(EFalse), iDocked(EFalse), iUndockedDouble(EFalse), iPaletteGeneration(0), iConnected(EFalse), iGroupOpen(EFalse), iWindowOpen(EFalse),
      iBorderWindowOpen(EFalse), iBlackBorders(EFalse), iBordersVisible(EFalse),
      iHasFrame(EFalse), iNeedsFullPresent(ETrue), iVideoVisible(ETrue)
{
}

CIndexedDisplay* CIndexedDisplay::NewL(const TSize& aSize, TSetupTrace aTrace,
                                        TAny* aContext, volatile TInt* aZoom, TBool aOwnFocus)
{
    CIndexedDisplay* display = new(ELeave) CIndexedDisplay(aSize);
    CleanupStack::PushL(display);
    display->ConstructL(aTrace, aContext, aZoom, aOwnFocus);
    CleanupStack::Pop();
    return display;
}

void CIndexedDisplay::ConstructL(TSetupTrace aTrace, TAny* aContext, volatile TInt* aZoom,
                                 TBool aOwnFocus)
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
    User::LeaveIfError(iGroup->Construct(1, aOwnFocus));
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
    UpdateShadow();
    if (iBorderWindowOpen)
        iWindow->SetOrdinalPosition(0);
    if (iZoom)
    {
        iGroup->EnableScreenChangeEvents();
        TTimeIntervalMicroSeconds32 tickPeriod;
        if (UserHal::TickPeriod(tickPeriod) == KErrNone && tickPeriod.Int() > 0)
            iDoubleTapTicks = 400000 / tickPeriod.Int();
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
    for (TInt index = 0; index < NativePaletteSize; ++index)
    {
        const TRgb colour = palette->GetEntry(index);
        iPaletteColours[index].red = colour.Red();
        iPaletteColours[index].green = colour.Green();
        iPaletteColours[index].blue = colour.Blue();
    }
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
    if (!iBitmap->WriteDoubled(aData, aStride, iSize, iRowBytes, *this))
        return EFalse;
    ++iDirectDoubleUploads;
    return ETrue;
}

void CIndexedDisplay::SetNativePatterns(const TUint8* aTable)
{
    iNativePatterns = ETrue;
    for (TInt i = 0; i < 256; ++i, aTable += 5)
    {
        iSingleIndices[i] = aTable[0];
        iPairs[i] = aTable[1] | (aTable[2] << 8);
        iBottomPairs[i] = aTable[3] | (aTable[4] << 8);
    }
}

void CIndexedDisplay::WriteDoubledRows(const TUint8* aData, TUint8* aOut,
                                       TUint aWidth, TUint aStride) const
{
    DoubleIndexedRow(aData, reinterpret_cast<TUint16*>(aOut), aWidth, iPairs);
    if (iNativePatterns)
        DoubleIndexedRow(aData, reinterpret_cast<TUint16*>(aOut + aStride), aWidth, iBottomPairs);
    else
        Mem::Copy(aOut + aStride, aOut, 2 * aWidth);
}

TInt CIndexedDisplay::PrepareSize(TSize& aSize)
{
    const TInt error = ApplyZoom();
    aSize = iDrawSize;
    return error;
}

TInt CIndexedDisplay::UploadPrepared(const TUint8* aData, TUint aBytes, TUint aStride,
                                     const TRect* aRects, TInt aCount)
{
    const TUint width = iDrawSize.iWidth;
    const TUint lastRow = iDrawSize.iHeight - 1;
    if (!aData || aStride < width || aBytes < width ||
        lastRow > (aBytes - width) / aStride)
        return KErrArgument;

    if (!iHasFrame || !SupportsDamage())
        aCount = -1;
    if (aCount > MaxDamageRects || (aCount > 0 && !aRects))
        return KErrArgument;
    if (!aCount)
    {
        ++iUnchangedUploads;
        return KErrNone;
    }
    TUint copied = width * iDrawSize.iHeight;
    if (aCount > 0)
    {
        copied = 0;
        for (TInt i = 0; i < aCount; ++i)
        {
            const TRect& r = aRects[i];
            if (r.iTl.iX < 0 || r.iTl.iY < 0 || r.iBr.iX > iSize.iWidth ||
                r.iBr.iY > iSize.iHeight || r.Width() <= 0 || r.Height() <= 0)
                return KErrArgument;
            copied += 4 * r.Width() * r.Height();
        }
    }
    if (iBitmap->WritePrepared(aData, aStride, iDrawSize, iRowBytes, aRects, aCount))
    {
        if (aCount > 0)
            ++iPartialUploads;
    }
    else
    {
        copied = width * iDrawSize.iHeight;
        TPtr8 row(iRow, iRowBytes, iRowBytes);
        for (TInt y = 0; y < iDrawSize.iHeight; ++y)
        {
            Mem::Copy(iRow, aData + y * aStride, width);
            iBitmap->SetScanLine(row, y);
        }
    }
    iPreparedCopyBytes += copied;
    iHasFrame = ETrue;
    return KErrNone;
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
            if (iNativePatterns)
                for (TUint x = 0; x < width; ++x)
                    iRow[x] = iSingleIndices[iRow[x]];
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
                if (iNativePatterns)
                    DoubleIndexedRow(aData + static_cast<TUint>(y) * aStride,
                                     reinterpret_cast<TUint16*>(iRow), width, iBottomPairs);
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
            if (iNativePatterns)
                for (TInt x = 0; x < iDrawSize.iWidth; ++x)
                    iRow[x] = iSingleIndices[iRow[x]];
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
                if (iNativePatterns)
                    for (TInt x = 0; x < iDrawSize.iWidth; ++x)
                        iRow[x] = iSingleIndices[iRow[x]];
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
    TInt mode = *iZoom;
    const TBool undock = mode == EDouble && iViewOptions && iViewOptions->iUndockDouble;
    const TBool canvasOnly = iViewOptions && !iDocked;
    if (canvasOnly && ((iBackgroundOverlay && mode >= EFull) || undock))
        mode = EHalf;
    const TBool centerDouble = undock && !canvasOnly;
    if (mode == iAppliedZoom && centerDouble == iUndockedDouble && !iRestoreCanvasOrigin)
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
    if (mode == EFull || mode == EFastFull || centerDouble)
        iOrigin = TPoint((iScreenSize.iWidth - size.iWidth) / 2,
                         (iScreenSize.iHeight - size.iHeight) / 2);
    else if (iDocked)
        DockOrigin();
    else if (iRestoreCanvasOrigin ||
             (canvasOnly && (iAppliedZoom >= EFull || iUndockedDouble) &&
              iViewOptions->iWindowedCanvasOrigin))
    {
        const TUint origin = iRestoreCanvasOrigin ? iRestoreCanvasOrigin : iViewOptions->iWindowedCanvasOrigin;
        iOrigin = TPoint(origin & 0xffff, (origin >> 16) & 0x7fff);
    }
    else if (!canvasOnly && (iAppliedZoom == EFull || iAppliedZoom == EFastFull || iAppliedZoom == EDouble))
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
    iUndockedDouble = centerDouble;
    iRestoreCanvasOrigin = 0;
    RememberWindowedOrigin();
    UpdateShadow();
    UpdateBlackBorders();
    iVerifiedLcd = 0;
    InvalidateWindowedLcd();
    iNeedsFullPresent = ETrue;
    return KErrNone;
}

void CIndexedDisplay::RunL()
{
    if (iStatus.Int() != KErrNone)
        return;
    TWsEvent event;
    iWs.GetEvent(event);
    if (event.Type() == EEventFocusLost || event.Type() == EEventFocusGained)
    {
        iVerifiedLcd = 0;
        InvalidateWindowedLcd();
    }
    if (event.Type() == EEventScreenDeviceChanged)
    {
        ++iPaletteGeneration;
        iVerifiedLcd = 0;
        InvalidateWindowedLcd();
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
                iPointerMoved = EFalse;
                iPointerDown = pointer.iParentPosition;
                iDragStart = iDocked ? iPanelAnchor : iOrigin;
            }
        }
        else if (pointer.iType == TPointerEvent::EDrag && iDragging)
        {
            const TPoint delta = pointer.iParentPosition - iPointerDown;
            if (!WithinTapDistance(delta, 3))
                iPointerMoved = ETrue;
            if (iPointerMoved)
            {
                iTapPending = EFalse;
                TPoint target = iDragStart + delta;
                if (!iDocked)
                {
                    iOrigin = target;
                    ClampOrigin();
                    InvalidateWindowedLcd();
                    iWindow->SetPosition(iOrigin);
                    iWs.Flush();
                    RememberWindowedOrigin();
                    target = TPoint(iOrigin.iX, iOrigin.iY + iDrawSize.iHeight);
                }
                if (iViewOptions)
                {
                    const TUint x = Max(0, Min(iScreenSize.iWidth, target.iX));
                    const TUint y = Max(0, Min(iScreenSize.iHeight, target.iY));
                    iViewOptions->iCanvasDragAnchor = x | (y << 16);
                    iViewOptions->iCanvasDragRevision = iViewOptions->iCanvasDragRevision + 1;
                }
            }
        }
        else if (pointer.iType == TPointerEvent::EButton1Up)
        {
            const TPoint delta = pointer.iParentPosition - iPointerDown;
            if (iDragging && iBackgroundOverlay && iViewOptions && !iPointerMoved &&
                WithinTapDistance(delta, 3) && iDoubleTapTicks)
            {
                const TUint now = User::TickCount();
                const TPoint distance = pointer.iParentPosition - iLastTapPosition;
                if (iTapPending && now - iLastTapTick <= iDoubleTapTicks &&
                    WithinTapDistance(distance, 8))
                {
                    iViewOptions->iCanvasActivateRevision = iViewOptions->iCanvasActivateRevision + 1;
                    iTapPending = EFalse;
                }
                else
                {
                    iLastTapTick = now;
                    iLastTapPosition = pointer.iParentPosition;
                    iTapPending = ETrue;
                }
            }
            iDragging = EFalse;
        }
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

void CIndexedDisplay::RememberWindowedOrigin()
{
    if (iViewOptions && iAppliedZoom < EFull && !iUndockedDouble)
        iViewOptions->iWindowedCanvasOrigin =
            0x80000000U | static_cast<TUint>(iOrigin.iX) | (static_cast<TUint>(iOrigin.iY) << 16);
}

void CIndexedDisplay::SetPanelAnchor(TViewOptions& aOptions, TBool aCanvasOnly)
{
    if (!iViewOptions && aCanvasOnly)
        iRestoreCanvasOrigin = aOptions.iWindowedCanvasOrigin;
    iViewOptions = &aOptions;
    const TBool docked = !aCanvasOnly;
    if (iDocked != docked)
    {
        iDragging = iTapPending = EFalse;
        iVerifiedLcd = 0;
        InvalidateWindowedLcd();
    }
    if (!docked)
    {
        iDocked = EFalse;
        return;
    }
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
    InvalidateWindowedLcd();
    iWindow->SetPosition(iOrigin);
    iWs.Flush();
    // A new worker may still be at native size until ApplyZoom runs.
    if (iAppliedZoom == *iZoom)
        RememberWindowedOrigin();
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

void CIndexedDisplay::UpdateShadow()
{
    const TBool full = iAppliedZoom >= EFull || iDrawSize == iScreenSize;
    iWindow->SetShadowHeight(1);
    iWindow->SetShadowDisabled(full);
}

void CIndexedDisplay::SetBlackBorders(TBool aEnabled)
{
    if (iBlackBorders == aEnabled)
        return;
    iBlackBorders = aEnabled;
    UpdateBlackBorders();
    iWs.Flush();
}

void CIndexedDisplay::SetBackgroundOverlay(TBool aEnabled)
{
    if (iBackgroundOverlay == aEnabled)
        return;
    iBackgroundOverlay = aEnabled;
    iTapPending = iDragging = EFalse;
    iVerifiedLcd = 0;
    InvalidateWindowedLcd();
    ApplyGroupOrder();
    iWs.Flush();
}

void CIndexedDisplay::ApplyGroupOrder()
{
    if (iMenuBehind)
        iGroup->SetOrdinalPosition(1, iMenuPriority);
    else
        iGroup->SetOrdinalPosition(0, iBackgroundOverlay ? 1 : 0);
}

void CIndexedDisplay::SetMenuBehind(TBool aEnabled, TInt aUiPriority)
{
    if (iMenuBehind == aEnabled)
        return;
    iMenuBehind = aEnabled;
    iMenuPriority = aUiPriority;
    ApplyGroupOrder();
    iWs.Flush();
    iWs.GetFocusWindowGroup();
}

void CIndexedDisplay::SetVideoVisible(TBool aVisible)
{
    if (iVideoVisible == aVisible)
        return;
    iVideoVisible = aVisible;
    iVerifiedLcd = 0;
    InvalidateWindowedLcd();
    iNeedsFullPresent = ETrue;
    if (aVisible)
        ApplyGroupOrder();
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
    iVerifiedLcd = 0;
    iGc->Activate(*iWindow);
    iGc->BitBlt(TPoint(0, 0), iBitmap);
    iGc->Deactivate();
    iWindow->UpdateScreen();
    iWs.Flush();
    iNeedsFullPresent = EFalse;
    return KErrNone;
}

TInt CIndexedDisplay::PresentIndexedFallback(const TUint8* aData, TUint aBytes,
                                            TUint aStride, TBool aPrepared)
{
    const TInt error = aPrepared ? UploadPrepared(aData, aBytes, aStride) :
        UploadIndexed(aData, aBytes, aStride);
    return error == KErrNone ? Present() : error;
}

TBool CIndexedDisplay::HasFocusGroup(TInt aGroup)
{
    return aGroup > 0 && iWs.GetFocusWindowGroup() == aGroup;
}

TBool CIndexedDisplay::CanWriteLcd(const TViewOptions& aOptions)
{
    return !iBackgroundOverlay && !iDragging && !aOptions.iMenuHold &&
           !(aOptions.iVisibilityRequest & 1) && aOptions.iZoom == EFastFull &&
           iScreen->DisplayMode() == EColor256 &&
           HasFocusGroup(aOptions.iForegroundGroup);
}

void CIndexedDisplay::InvalidateWindowedLcd()
{
    iWindowedBase = 0;
    ++iGeometryGeneration;
}

const TUint8* CIndexedDisplay::WindowedIndexedRow(const TUint8* aData, TUint aStride, TInt aY)
{
    if (iDrawSize == iSize && !iNativePatterns)
        return aData + aY * aStride;
    if (iDrawSize == TSize(2 * iSize.iWidth, 2 * iSize.iHeight))
    {
        const TUint16* pairs = iNativePatterns && (aY & 1) ? iBottomPairs : iPairs;
        DoubleIndexedRow(aData + (aY / 2) * aStride, reinterpret_cast<TUint16*>(iRow),
                         iSize.iWidth, pairs);
        return iRow;
    }

    if (iDrawSize == iSize)
        Mem::Copy(iRow, aData + aY * aStride, iSize.iWidth);
    else if (iAppliedZoom == EHalf)
        HalfIndexedRow(aData + (2 * aY) * aStride, iRow, iDrawSize.iWidth);
    else
        MapIndexedRow(aData + iRows[aY] * aStride, iRow, iDrawSize.iWidth, iColumns);
    if (iNativePatterns)
        for (TInt x = 0; x < iDrawSize.iWidth; ++x)
            iRow[x] = iSingleIndices[iRow[x]];
    return iRow;
}

TInt CIndexedDisplay::PresentWindowedLcd(const TUint8* aData, TUint aBytes, TUint aStride,
                                       const TViewOptions& aOptions, TBool aPrepared)
{
    const TInt error = ApplyZoom();
    if (error != KErrNone)
        return error;
    const TUint width = iDrawSize.iWidth, height = iDrawSize.iHeight;
    const TUint sourceWidth = aPrepared ? width : iSize.iWidth;
    const TUint sourceHeight = aPrepared ? height : iSize.iHeight;
    if (!aData || aStride < sourceWidth || aBytes < sourceWidth ||
        sourceHeight - 1 > (aBytes - sourceWidth) / aStride)
        return KErrArgument;
    if (!aOptions.iWindowedLcd || aOptions.iMenuHold || (aOptions.iVisibilityRequest & 1) || !iVideoVisible ||
        iDragging || iBackgroundOverlay || iScreen->DisplayMode() != EColor256 ||
        !HasFocusGroup(aOptions.iForegroundGroup))
    {
        InvalidateWindowedLcd();
        return PresentIndexedFallback(aData, aBytes, aStride, aPrepared);
    }

    TPckgBuf<TScreenInfoV01> info;
    UserSvr::ScreenInfo(info);
    if (!info().iScreenAddressValid || !info().iScreenAddress ||
        info().iScreenSize != TSize(640, 480) || info().iScreenSize != iScreenSize)
    {
        InvalidateWindowedLcd();
        return PresentIndexedFallback(aData, aBytes, aStride, aPrepared);
    }
    WindowedLcdSurface surface = {
        static_cast<TUint8*>(info().iScreenAddress) + 512, 640 * 480, 640, 640, 480,
        static_cast<TUint>(iOrigin.iX), static_cast<TUint>(iOrigin.iY), width, height,
        LcdEColor256, iGeometryGeneration
    };
    if (!ValidWindowedLcd(surface, iGeometryGeneration))
    {
        InvalidateWindowedLcd();
        return PresentIndexedFallback(aData, aBytes, aStride, aPrepared);
    }

    TUint8* const base = surface.pixels + surface.y * surface.pitch + surface.x;
    TBool verified = base == iWindowedBase;
    if (verified)
    {
        // An external redraw can change pixels even while the app has focus.
        const volatile TUint8* observed = base;
        for (TUint row = 0; row < 3 && verified; ++row)
            for (TUint column = 0; column < 3 && verified; ++column)
                verified = observed[((height - 1) * row / 2) * 640 + (width - 1) * column / 2]
                    == iWindowedProbes[3 * row + column];
    }
    if (!verified)
    {
        iWindowedBase = 0;
        const TInt result = PresentIndexedFallback(aData, aBytes, aStride, aPrepared);
        if (result != KErrNone)
            return result;
        if (iWindow->Position() != iOrigin || iWindow->Size() != iDrawSize)
            return KErrNone;
        TBool varied = EFalse;
        const volatile TUint8* observed = base;
        for (TUint row = 0; row < 3; ++row)
        {
            const TUint y = (height - 1) * row / 2;
            const TUint8* expected = aPrepared ? aData + y * aStride : WindowedIndexedRow(aData, aStride, y);
            for (TUint column = 0; column < 3; ++column)
            {
                const TUint x = (width - 1) * column / 2;
                const TUint index = 3 * row + column;
                if (observed[640 * y + x] != expected[x])
                {
                    ++iLcdVerificationFailures;
                    return KErrNone;
                }
                iWindowedProbes[index] = expected[x];
                varied |= expected[x] != iWindowedProbes[0];
            }
        }
        if (varied)
            iWindowedBase = base;
        return KErrNone;
    }

    if ((aOptions.iVisibilityRequest & 1) || aOptions.iMenuHold || !aOptions.iWindowedLcd)
    {
        InvalidateWindowedLcd();
        return PresentIndexedFallback(aData, aBytes, aStride, aPrepared);
    }
    if (aPrepared || (iDrawSize == iSize && !iNativePatterns))
    {
        if (!CopyWindowedLcdNative(surface, iGeometryGeneration, aData, aBytes, aStride))
            return KErrArgument;
    }
    else
        for (TUint y = 0; y < height; ++y)
            Mem::Copy(base + y * 640, WindowedIndexedRow(aData, aStride, y), width);
    for (TUint row = 0; row < 3; ++row)
    {
        const TUint y = (height - 1) * row / 2;
        const TUint8* expected = aPrepared ? aData + y * aStride : WindowedIndexedRow(aData, aStride, y);
        for (TUint column = 0; column < 3; ++column)
            iWindowedProbes[3 * row + column] = expected[(width - 1) * column / 2];
    }
    ++iDirectLcdFrames;
    iDirectLcdBytes += width * height;
    iNeedsFullPresent = ETrue;
    return KErrNone;
}

TBool CIndexedDisplay::VerifyLcd(const TUint8* aBase, const TUint8* aData,
                                 TUint aStride, TBool aPrepared) const
{
    // Compare several points across the video rectangle after a normal
    // Window Server blit. A flat image cannot establish pitch or origin.
    const TInt width = aPrepared ? iDrawSize.iWidth : 640;
    const TInt height = aPrepared ? iDrawSize.iHeight : 480;
    const TInt firstY = (height / 8) & ~1;
    const TInt firstX = (width / 8) & ~1;
    const TUint8 first = aPrepared ? aData[firstY * aStride + firstX] :
        aData[(firstY / 2) * aStride + firstX / 2];
    TBool varied = EFalse;
    for (TInt row = 1; row <= 7; ++row)
    {
        const TInt y = (height * row / 8) & ~1;
        for (TInt column = 1; column <= 7; ++column)
        {
            const TInt x = (width * column / 8) & ~1;
            const TUint8* source = aPrepared ? aData + y * aStride + x :
                aData + (y / 2) * aStride + x / 2;
            const TUint8* screen = aBase + y * 640 + x;
            if (aPrepared)
            {
                if (screen[0] != source[0] || screen[1] != source[1] ||
                    screen[640] != source[aStride] || screen[641] != source[aStride + 1])
                    return EFalse;
                varied |= source[0] != first;
            }
            else
            {
                const TUint8 index = *source;
                const TUint16 top = iPairs[index];
                const TUint16 bottom = iNativePatterns ? iBottomPairs[index] : top;
                if (!MatchesDoubledPixel(screen, 640, top, bottom))
                    return EFalse;
                varied |= top != iPairs[first] || (iNativePatterns && bottom != iBottomPairs[first]);
            }
        }
    }
    return varied;
}

TInt CIndexedDisplay::PresentFastIndexed(const TUint8* aData, TUint aBytes,
                                        TUint aStride, TViewOptions& aOptions,
                                        const TRect* aRects, TInt aCount)
{
    return PresentFastSurface(aData, aBytes, aStride, aOptions, EFalse, aRects, aCount);
}

TBool CIndexedDisplay::CanDeferPrepared(const TViewOptions& aOptions) const
{
    return aOptions.iZoom == EFastFull && iAppliedZoom == EFastFull &&
        iVideoVisible && !iBackgroundOverlay &&
        iScreenSize == TSize(640, 480) && iScreen->DisplayMode() == EColor256 &&
        iDrawSize.iWidth == 2 * iSize.iWidth && iDrawSize.iHeight == 2 * iSize.iHeight &&
        iDrawSize.iWidth > 0 && iDrawSize.iWidth <= 640 &&
        iDrawSize.iHeight > 0 && iDrawSize.iHeight <= 480 &&
        iOrigin == TPoint((640 - iDrawSize.iWidth) / 2, (480 - iDrawSize.iHeight) / 2);
}

TInt CIndexedDisplay::PresentFastPrepared(const TUint8* aData, TUint aBytes,
                                         TUint aStride, TViewOptions& aOptions)
{
    return PresentFastSurface(aData, aBytes, aStride, aOptions, ETrue, 0, -1);
}

TInt CIndexedDisplay::PresentFastSurface(const TUint8* aData, TUint aBytes,
                                        TUint aStride, TViewOptions& aOptions, TBool aPrepared,
                                        const TRect* aRects, TInt aCount)
{
    if (!aPrepared && !ValidSpan(aData, aBytes, aStride, iSize.iWidth))
        return KErrArgument;
    if (aPrepared ? !CanDeferPrepared(aOptions) :
        (iSize != TSize(320, 240) || iScreenSize != TSize(640, 480)))
        return PresentIndexedFallback(aData, aBytes, aStride, aPrepared);
    if (aCount > 0 && !aRects)
        return KErrArgument;
    for (TInt i = 0; i < aCount; ++i)
    {
        const TRect& r = aRects[i];
        if (r.iTl.iX < 0 || r.iTl.iY < 0 || r.iBr.iX > iSize.iWidth ||
            r.iBr.iY > iSize.iHeight || r.Width() <= 0 || r.Height() <= 0)
            return KErrArgument;
    }
    if (aPrepared)
    {
        const TUint width = iDrawSize.iWidth;
        const TUint lastRow = iDrawSize.iHeight - 1;
        if (!aData || aStride < width || aBytes < width ||
            lastRow > (aBytes - width) / aStride)
            return KErrArgument;
    }
    if (!CanWriteLcd(aOptions))
    {
        iVerifiedLcd = 0;
        return PresentIndexedFallback(aData, aBytes, aStride, aPrepared);
    }
    const TInt zoomError = aPrepared ? KErrNone : ApplyZoom();
    if (zoomError != KErrNone)
        return zoomError;

    TPckgBuf<TScreenInfoV01> info;
    UserSvr::ScreenInfo(info);
    if (!info().iScreenAddressValid || !info().iScreenAddress ||
        info().iScreenSize != TSize(640, 480))
    {
        iVerifiedLcd = 0;
        return PresentIndexedFallback(aData, aBytes, aStride, aPrepared);
    }

    // EDOOM uses a 512-byte palette prefix on the original netBook.
    // A real Window Server reference frame must confirm it before we write.
    TUint8* base = static_cast<TUint8*>(info().iScreenAddress) + 512;
    if (reinterpret_cast<TUint>(base) & 1)
        return PresentIndexedFallback(aData, aBytes, aStride, aPrepared);
    if (aPrepared)
        base += iOrigin.iY * 640 + iOrigin.iX;
    if (base != iVerifiedLcd)
    {
        const TInt result = PresentIndexedFallback(aData, aBytes, aStride, aPrepared);
        if (result != KErrNone)
            return result;
        if (CanWriteLcd(aOptions) && VerifyLcd(base, aData, aStride, aPrepared))
            iVerifiedLcd = base;
        else
            ++iLcdVerificationFailures;
        return KErrNone;
    }

    if (!CanWriteLcd(aOptions))
    {
        iVerifiedLcd = 0;
        return PresentIndexedFallback(aData, aBytes, aStride, aPrepared);
    }
    if (aPrepared)
    {
        const TInt width = iDrawSize.iWidth;
        const TInt height = iDrawSize.iHeight;
        if (width == 640 && aStride == 640)
            Mem::Copy(base, aData, height * 640);
        else
            for (TInt y = 0; y < height; ++y)
                Mem::Copy(base + y * 640, aData + y * aStride, width);
        iDirectLcdBytes += width * height;
    }
    else
    {
        const TRect full(TPoint(0, 0), iSize);
        const TRect* spans = aCount < 0 ? &full : aRects;
        const TInt count = aCount < 0 ? 1 : aCount;
        for (TInt i = 0; i < count; ++i)
        {
            const TRect& r = spans[i];
            const TInt x = r.iTl.iX, width = r.Width();
            for (TInt y = r.iTl.iY; y < r.iBr.iY; ++y)
            {
                TUint8* row = base + 1280 * y + 2 * x;
                WriteDoubledRows(aData + y * aStride + x, row, width, 640);
            }
            iDirectLcdBytes += 4 * width * r.Height();
        }
        if (aCount >= 0)
            ++iPartialLcdFrames;
    }
    ++iDirectLcdFrames;
    iNeedsFullPresent = ETrue; // The Window Server backup is now stale.
    return KErrNone;
}

TInt CIndexedDisplay::VerifyFinalFastIndexed(const TUint8* aData, TUint aStride,
                                            TViewOptions& aOptions)
{
    TPckgBuf<TScreenInfoV01> info;
    UserSvr::ScreenInfo(info);
    if (!iVerifiedLcd || iSize != TSize(320, 240) || !CanWriteLcd(aOptions) ||
        !info().iScreenAddressValid || !info().iScreenAddress ||
        info().iScreenSize != TSize(640, 480) ||
        static_cast<const TUint8*>(info().iScreenAddress) + 512 != iVerifiedLcd)
        return KErrNotReady;
    for (TInt y = 0; y < 240; ++y)
    {
        const TUint8* row = iVerifiedLcd + 1280 * y;
        const TUint8* source = aData + y * aStride;
        for (TInt x = 0; x < 320; ++x)
        {
            const TUint16 top = iPairs[source[x]];
            const TUint16 bottom = iNativePatterns ? iBottomPairs[source[x]] : top;
            if (!MatchesDoubledPixel(row + 2 * x, 640, top, bottom))
                return KErrCorrupt;
        }
    }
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
