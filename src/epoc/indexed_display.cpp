#include "indexed_display.h"

namespace cinema
{
CIndexedDisplay::CIndexedDisplay(const TSize& aSize)
    : iGroup(0), iWindow(0), iScreen(0), iGc(0), iBitmap(0), iRow(0),
      iSize(aSize), iOrigin(0, 0), iConnected(EFalse), iGroupOpen(EFalse), iWindowOpen(EFalse),
      iHasFrame(EFalse)
{
}

CIndexedDisplay* CIndexedDisplay::NewL(const TSize& aSize, TSetupTrace aTrace,
                                        TAny* aContext, TBool aBesideMenu)
{
    CIndexedDisplay* display = new(ELeave) CIndexedDisplay(aSize);
    CleanupStack::PushL(display);
    display->ConstructL(aTrace, aContext, aBesideMenu);
    CleanupStack::Pop();
    return display;
}

void CIndexedDisplay::ConstructL(TSetupTrace aTrace, TAny* aContext, TBool aBesideMenu)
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
    const TSize screenSize = iScreen->SizeInPixels();
    if (iScreen->DisplayMode() != EColor256 || iSize.iWidth > screenSize.iWidth ||
        iSize.iHeight > screenSize.iHeight)
        User::Leave(KErrNotSupported);

    if (aBesideMenu)
    {
        // The player window is in a separate, foreground group. Keep it
        // entirely in the right half so it cannot cover the left File menu.
        if (iSize.iWidth > screenSize.iWidth / 2)
            User::Leave(KErrNotSupported);
        iOrigin = TPoint(screenSize.iWidth - iSize.iWidth,
                         (screenSize.iHeight - iSize.iHeight) / 2);
    }

    // R5 window client handles bind to the session's command buffer.
    // Construct the wrappers only after Connect has established the buffer.
    if (aTrace)
        aTrace(aContext, _L8("window_group_connect"));
    iGroup = new(ELeave) RWindowGroup(iWs);
    User::LeaveIfError(iGroup->Construct(1, EFalse));
    iGroupOpen = ETrue;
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
    iGroup->SetOrdinalPosition(0);
    if (aTrace)
        aTrace(aContext, _L8("graphics_context"));
    User::LeaveIfError(iScreen->CreateContext(iGc));

    if (aTrace)
        aTrace(aContext, _L8("bitmap_create"));
    iBitmap = new(ELeave) CWsBitmap(iWs);
    User::LeaveIfError(iBitmap->Create(iSize, EColor256));
    const TInt rowBytes = CFbsBitmap::ScanLineLength(iSize.iWidth, EColor256);
    if (rowBytes < iSize.iWidth)
        User::Leave(KErrCorrupt);
    iRow = HBufC8::NewL(rowBytes);
    TPtr8 row = iRow->Des();
    row.SetLength(rowBytes);
    row.FillZ();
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
    delete iRow;
    delete iBitmap;
    delete iGc;
    if (iWindowOpen)
        iWindow->Close();
    delete iWindow;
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

TInt CIndexedDisplay::UploadIndexed(const TUint8* aData, TUint aBytes, TUint aStride)
{
    const TUint width = iSize.iWidth;
    if (!ValidSpan(aData, aBytes, aStride, width))
        return KErrArgument;
    TPtr8 row = iRow->Des();
    for (TInt y = 0; y < iSize.iHeight; ++y)
    {
        Mem::Copy(&row[0], aData + static_cast<TUint>(y) * aStride, width);
        iBitmap->SetScanLine(row, y);
    }
    iHasFrame = ETrue;
    return KErrNone;
}

TInt CIndexedDisplay::UploadRgb24(const TUint8* aData, TUint aBytes, TUint aStride)
{
    if (!ValidSpan(aData, aBytes, aStride, 3U * static_cast<TUint>(iSize.iWidth)))
        return KErrArgument;

    TPtr8 row = iRow->Des();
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

TInt CIndexedDisplay::Present()
{
    if (!iHasFrame)
        return KErrNotReady;
    iGc->Activate(*iWindow);
    iGc->BitBlt(TPoint(0, 0), iBitmap);
    iGc->Deactivate();
    iWindow->UpdateScreen();
    iWs.Flush();
    return KErrNone;
}

TRgb CIndexedDisplay::SampleOrigin()
{
    TRgb pixel;
    iScreen->GetPixel(pixel, iOrigin);
    return pixel;
}
}
