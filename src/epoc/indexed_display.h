#ifndef CINEMA_INDEXED_DISPLAY_H
#define CINEMA_INDEXED_DISPLAY_H

#include <w32std.h>
#include "palette_render.h"

namespace cinema
{
enum { KControlPanelWidth = 320 };
enum TZoom { EHalf, ENative, EDouble, EFull, EFastFull };
enum TMenuHold { EMenuClosed, EMenuWindowed, EMenuFull };
struct TViewOptions
{
    volatile TInt iZoom;
    volatile TInt iVolume;
    volatile TInt iPauseRequested;
    volatile TInt iForegroundGroup;
    // Odd requests hide the window. Even requests show it. The worker
    // acknowledges the exact request after applying it in Window Server.
    volatile TUint iVisibilityRequest;
    volatile TUint iVisibilityApplied;
    volatile TInt iBlackBorders, iUndockDouble, iTapZoom;
    volatile TUint iTapZoomRevision;
    // The aligned anchor word holds the panel x in the lower half and y in the upper half.
    volatile TUint iPanelAnchor;
    // Bit 31 marks an established windowed origin; the other bits hold x and y.
    volatile TUint iWindowedCanvasOrigin;
    volatile TUint iPlayedSamples;
    volatile TInt iPaused;
    volatile TUint iCanvasDragAnchor, iCanvasDragRevision;
    volatile TUint iCanvasActivateRevision;
    volatile TInt iCanvasOnly;
    volatile TInt iAlwaysOnTop, iStopRequested, iDebugLogs;
    volatile TUint iSeekTarget, iSeekRequest, iSeekApplied;
    volatile TInt iPaletteMode;
    volatile TInt iWindowedLcd;
    volatile TInt iMenuHold, iMenuApplied, iMenuUiPriority;
};
class CWritableIndexedBitmap;

class CIndexedDisplay : public CActive
{
public:
    typedef void (*TSetupTrace)(TAny* aContext, const TDesC8& aStage);
    static CIndexedDisplay* NewL(const TSize& aSize, TSetupTrace aTrace = 0,
                                 TAny* aContext = 0, volatile TInt* aZoom = 0,
                                 TBool aOwnFocus = EFalse);
    ~CIndexedDisplay();

    // Copy an RGB24 surface into the staging bitmap. No source bytes are
    // retained. All bounds are checked before the first row is copied.
    enum { PaletteEntries = 4096 };
    const TUint8* PaletteIndex() const { return iPaletteIndex; }
    void SetNativePatterns(const TUint8* aTable);
    void WriteDoubledRows(const TUint8* aData, TUint8* aOut, TUint aWidth, TUint aStride) const;
    const PaletteRgb* PaletteColours() const { return iPaletteColours; }
    TUint PaletteGeneration() const { return iPaletteGeneration; }
    TInt PrepareSize(TSize& aSize);
    TSize DrawSize() const { return iDrawSize; }
    TInt ScreenMode() const { return iScreen->DisplayMode(); }
    TInt WindowGroupId() const { return iGroup->Identifier(); }
    TUint ScreenPixels() const { return iScreenSize.iWidth * iScreenSize.iHeight; }
    void InvalidatePrepared()
    {
        iVerifiedLcd = 0;
        InvalidateWindowedLcd();
        iNeedsFullPresent = ETrue;
    }
    // Source-coordinate changes for an already staged exact 2x surface.
    // A negative count requests a complete upload.
    TInt UploadPrepared(const TUint8* aData, TUint aBytes, TUint aStride,
                        const TRect* aRects = 0, TInt aCount = -1);
    TUint PreparedCopyBytes() const { return iPreparedCopyBytes; }
    TUint PartialUploads() const { return iPartialUploads; }
    TUint UnchangedUploads() const { return iUnchangedUploads; }
    TBool CanDeferPrepared(const TViewOptions& aOptions) const;
    TInt PresentFastPrepared(const TUint8* aData, TUint aBytes, TUint aStride,
                             TViewOptions& aOptions);
    enum { NativePaletteSize = 256 };
    TInt UploadIndexed(const TUint8* aData, TUint aBytes, TUint aStride);
    TUint DirectDoubleUploads() const { return iDirectDoubleUploads; }
    TInt UploadRgb24(const TUint8* aData, TUint aBytes, TUint aStride);
    // Present the last successful upload. This submits Window Server work;
    // it does not pace frames to the LCD refresh.
    TInt Present();
    void SetVideoVisible(TBool aVisible);
    void SetBackgroundOverlay(TBool aEnabled);
    void SetMenuBehind(TBool aEnabled, TInt aUiPriority);
    void SetBlackBorders(TBool aEnabled);
    void SetPanelAnchor(TViewOptions& aOptions, TBool aCanvasOnly = EFalse);
    TBool HasFocusGroup(TInt aGroup);
    TInt PresentWindowedLcd(const TUint8* aData, TUint aBytes, TUint aStride,
                           const TViewOptions& aOptions, TBool aPrepared);
    TInt PresentFastIndexed(const TUint8* aData, TUint aBytes, TUint aStride,
                            TViewOptions& aOptions, const TRect* aRects = 0, TInt aCount = -1);
    TUint DirectLcdFrames() const { return iDirectLcdFrames; }
    TUint DirectLcdBytes() const { return iDirectLcdBytes; }
    TUint PartialLcdFrames() const { return iPartialLcdFrames; }
    TInt VerifyFinalFastIndexed(const TUint8* aData, TUint aStride, TViewOptions& aOptions);
    TUint LcdVerificationFailures() const { return iLcdVerificationFailures; }
    // Rectangles are in source coordinates. Zero means no changed pixels.
    enum { MaxDamageRects = 12 };
    TBool SupportsDamage() const;
    TInt PresentDamage(const TRect* aRects, TInt aCount);
    TUint PartialPresents() const { return iPartialPresents; }
    TUint UnchangedPresents() const { return iUnchangedPresents; }
    // Synchronous diagnostic sample at the bitmap's screen origin.
    TRgb SampleOrigin();

private:
    enum { LcdProbeCount = 9 };
    void InvalidateWindowedLcd();
    void UpdateShadow();
    void ApplyGroupOrder();
    const TUint8* WindowedIndexedRow(const TUint8* aData, TUint aStride, TInt aY);
    explicit CIndexedDisplay(const TSize& aSize);
    TBool ValidSpan(const TUint8* aData, TUint aBytes, TUint aStride, TUint aRowBytes) const;
    void ConstructL(TSetupTrace aTrace, TAny* aContext, volatile TInt* aZoom, TBool aOwnFocus);

    void RunL();
    void DoCancel();
    TInt ApplyZoom();
    TBool UploadDoubleDirect(const TUint8* aData, TUint aStride);
    void ClampOrigin();
    void DockOrigin();
    void RememberWindowedOrigin();
    void UpdateBlackBorders();
    TBool CanWriteLcd(const TViewOptions& aOptions);
    TBool VerifyLcd(const TUint8* aBase, const TUint8* aData, TUint aStride, TBool aPrepared) const;
    TInt PresentFastSurface(const TUint8* aData, TUint aBytes, TUint aStride,
                            TViewOptions& aOptions, TBool aPrepared,
                            const TRect* aRects, TInt aCount);
    TInt PresentIndexedFallback(const TUint8* aData, TUint aBytes, TUint aStride, TBool aPrepared);

    RWsSession iWs;
    RWindowGroup* iGroup;
    RBackedUpWindow* iWindow;
    RBlankWindow* iBorderWindow;
    CWsScreenDevice* iScreen;
    CWindowGc* iGc;
    CWritableIndexedBitmap* iBitmap;
    TUint8* iRow;
    TUint16* iColumns;
    TUint16* iRows;
    TUint16 iPairs[256];
    TUint16 iBottomPairs[256];
    TUint8 iSingleIndices[256];
    TBool iNativePatterns;
    TInt iRowBytes;
    TUint iDirectDoubleUploads, iPartialPresents, iUnchangedPresents;
    TUint iPreparedCopyBytes, iPartialUploads, iUnchangedUploads;
    TSize iSize;
    TPoint iOrigin, iPanelAnchor;
    TUint iRestoreCanvasOrigin;
    TSize iScreenSize, iDrawSize;
    const TUint8* iVerifiedLcd;
    const TUint8* iWindowedBase;
    TUint iGeometryGeneration;
    TUint8 iWindowedProbes[LcdProbeCount];
    TUint iDirectLcdFrames, iLcdVerificationFailures, iDirectLcdBytes, iPartialLcdFrames;
    TPoint iPointerDown, iDragStart, iLastTapPosition;
    TUint iLastTapTick, iDoubleTapTicks;
    TBool iBackgroundOverlay, iTapPending, iPointerMoved;
    TBool iMenuBehind;
    TInt iMenuPriority;
    volatile TInt* iZoom;
    TViewOptions* iViewOptions;
    TInt iAppliedZoom, iPreviousZoom;
    TBool iDragging, iDocked, iUndockedDouble;
    TUint8 iPaletteIndex[PaletteEntries];
    PaletteRgb iPaletteColours[NativePaletteSize];
    TUint iPaletteGeneration;
    TBool iConnected;
    TBool iGroupOpen;
    TBool iWindowOpen;
    TBool iBorderWindowOpen, iBlackBorders, iBordersVisible;
    TBool iHasFrame, iNeedsFullPresent, iVideoVisible;
};
}

#endif
