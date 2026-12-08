#include "avi_playback.h"

#include <e32hal.h>

#include "avi_file.h"
#include "cinepak.h"
#include "msvideo1.h"
#ifdef CINEMA_NATIVE_PROBE
#include "indexed_scale.h"
#include "native_tile.h"
#endif
#ifdef CINEMA_PNT4_PROBE
#include "native_packet.h"
#endif
#ifdef CINEMA_SMC_PROBE
#include "smc_probe.h"
#endif
#include "indexed_display.h"
#include "stock_palette.h"
#include "pcm_audio.h"
#include "playback_clock.h"

namespace cinema
{
namespace
{
const TUint KMaxPacket = 256 * 1024;
const TUint KMaxSamples = 0x7fffffffU;

enum { KColourEntries = 4096 };
struct TColourCache
{
    PalettePattern iPatterns[KColourEntries];
    TUint8 iValid[KColourEntries];
    TUint8 iTiles[KColourEntries * 16];
};

void CheckAviL(AviResult aStatus)
{
    switch (aStatus)
    {
    case AviOk:
        return;
    case AviUnsupported:
        User::Leave(KErrNotSupported);
        break;
    case AviIoError:
        User::Leave(KErrGeneral);
        break;
    default:
        User::Leave(KErrCorrupt);
    }
}

class CPlayback : public CBase, public MPcmAudioObserver
{
public:
    CPlayback(RFile& aFile, TPlaybackStats& aStats)
        : iFile(aFile), iStats(aStats), iVideoSource(aFile), iAudioSource(aFile),
          iDecoder(0), iDisplay(0), iOptions(0), iAudio(0), iTimer(0), iFrame(0), iPacket(0),
#ifdef CINEMA_PNT4_PROBE
          iPacketScratch(0), iPacketScratchBytes(0),
#endif
          iVideoIndices(0), iStride(0),
          iFrameBytes(0), iRender(0), iColour(0), iColourCache(0), iPrepared(0),
          iPreparedBytes(0), iColourSize(0, 0), iColourMode(-1), iPaletteGeneration(0), iColourHasFrame(EFalse),
          iNativePreparedValid(EFalse), iNativeKey(EFalse), iLastDirtyDecoded(0),
          iAudioOffset(0), iAudioLeft(0), iBlockAlign(0), iQueued(0),
          iSegmentPlayed(0), iSegmentAccepted(0), iSeekBase(0), iSeekSerial(0),
          iSeekTarget(0), iSeekSkip(0), iStartTick(0), iLastAdvance(0), iDrainTick(0), iPauseTick(0), iError(KErrNone),
          iFormat(PcmSigned16LE), iAudioEnd(EFalse), iAudioPending(EFalse),
          iAudioDrained(EFalse), iVideoEnd(EFalse), iStaged(EFalse), iDeferredUpload(EFalse),
          iPaused(EFalse), iFocusHidden(EFalse), iCanvasOnly(EFalse), iSeeking(EFalse), iSeekFrameReady(EFalse), iSeekPreviewPending(EFalse)
    {
    }

    ~CPlayback()
    {
        delete iTimer;
        delete iAudio;
        if (iDisplay)
        {
            const TSize drawSize = iDisplay->DrawSize();
            iStats.iColourWidth = drawSize.iWidth;
            iStats.iColourHeight = drawSize.iHeight;
            iStats.iScreenMode = iDisplay->ScreenMode();
            iStats.iDirectDoubleUploads = iDisplay->DirectDoubleUploads();
            iStats.iPreparedCopyBytes = iDisplay->PreparedCopyBytes();
            iStats.iPartialUploads = iDisplay->PartialUploads();
            iStats.iUnchangedUploads = iDisplay->UnchangedUploads();
            iStats.iPartialPresents = iDisplay->PartialPresents();
            iStats.iUnchangedPresents = iDisplay->UnchangedPresents();
            iStats.iDirectLcdFrames = iDisplay->DirectLcdFrames();
            iStats.iDirectLcdBytes = iDisplay->DirectLcdBytes();
            iStats.iPartialLcdFrames = iDisplay->PartialLcdFrames();
            iStats.iLcdVerificationFailures = iDisplay->LcdVerificationFailures();
        }
        delete iDecoder;
        delete iColour;
        User::Free(iColourCache);
        User::Free(iPrepared);
        delete iDisplay;
        User::Free(iVideoIndices);
        User::Free(iPacket);
#ifdef CINEMA_PNT4_PROBE
        User::Free(iPacketScratch);
#endif
        User::Free(iFrame);
        iStats.iVideoReadTicks = iVideoSource.ReadTicks();
        iStats.iVideoReadCalls = iVideoSource.ReadCalls();
        iStats.iVideoCachedBytes = iVideoSource.CachedPayloadBytes();
        iStats.iAudioReadTicks = iAudioSource.ReadTicks();
        iStats.iAudioReadCalls = iAudioSource.ReadCalls();
        iStats.iAudioCachedBytes = iAudioSource.CachedPayloadBytes();
    }

    void PlayL(TPlaybackStageTrace aTrace, TAny* aContext, TViewOptions* aOptions,
               TPlaybackRenderOptions* aRender)
    {
        const TUint startup = User::TickCount();
        Mark(TPlaybackStats::EOpen, aTrace, aContext);
        TInt fileSize = 0;
        User::LeaveIfError(iFile.Size(fileSize));
        iStats.iSourceBytes = fileSize;
        iVideoSource.SetSize(fileSize);
        iAudioSource.SetSize(fileSize);
        CheckAviL(iVideoReader.Open(iVideoSource));
        CheckAviL(iAudioReader.Open(iAudioSource));
        const AviFormat& format = iVideoReader.Format();
        iStats.iSourceCodec = format.codec + 1;
        iStats.iSourceBits = format.videoBits;
        iStats.iSourceNativePatterns = format.nativePatterns;
        iStats.iSourceFrames = format.videoLength;
        iStats.iSourceAudioRate = format.audioRate;
        if (!iVideoClock.Reset(format))
            User::Leave(KErrNotSupported);

        iStats.iSourceWidth = format.width;
        iStats.iSourceHeight = format.height;
        iStats.iVideoRate = format.videoRate;
        iStats.iVideoScale = format.videoScale;
        iStats.iPcmBits = format.audioBits;
        iBlockAlign = format.audioBlockAlign;
        iFormat = format.audioBits == 16 ? PcmSigned16LE : PcmUnsigned8;

        TTimeIntervalMicroSeconds32 tick;
        User::LeaveIfError(UserHal::TickPeriod(tick));
        if (tick.Int() <= 0 || tick.Int() > 1000000)
            User::Leave(KErrNotSupported);
        iStats.iTickUs = tick.Int();
        iStats.iFinalLcdStatus = KErrNotReady;

        Mark(TPlaybackStats::EAllocate, aTrace, aContext);
        iOptions = aOptions;
        iRender = aRender;
        const TBool benchmarkView = !iOptions && iRender &&
            (iRender->iZoom == EFastFull || iRender->iCompareDisplay);
        if (benchmarkView)
        {
            Mem::FillZ(&iBenchmarkView, sizeof(iBenchmarkView));
            iBenchmarkView.iZoom = iRender->iZoom;
            iBenchmarkView.iWindowedLcd = iRender->iWindowedLcd;
            iBenchmarkView.iVolume = 100;
            iBenchmarkView.iPaletteMode = iRender->iPaletteMode;
            iOptions = &iBenchmarkView;
        }
        const TBool video1 = format.codec == AviMsVideo1;
        const TBool smc = format.codec == AviSmc;
        const TBool native = format.codec == AviNativeTile;
#ifdef CINEMA_NATIVE_PROBE
        if (native)
            iDecoder = new(ELeave) NativeTileDecoder(format.nativeFourColours);
        else
#endif
#ifdef CINEMA_SMC_PROBE
        if (smc)
            iDecoder = new(ELeave) SmcProbeDecoder;
        else
#endif
        if (video1)
            iDecoder = new(ELeave) MsVideo1Decoder;
        else
            iDecoder = new(ELeave) CinepakDecoder;
        const TBool colour = !native && (video1 || smc || iOptions ||
            (iRender && iRender->iPaletteMode != PaletteNearest));
        iStride = format.width * (colour ? 3 : 1);
        iFrameBytes = iStride * format.height;
        iFrame = static_cast<TUint8*>(User::AllocL(iFrameBytes));
        iPacket = static_cast<TUint8*>(User::AllocL(KMaxPacket));
#ifdef CINEMA_PNT4_PROBE
        if (format.nativePacketCompression)
        {
            iPacketScratchBytes = 1 + NativeTileDecoder::DictionaryBytes +
                17 * format.width * format.height / 16;
            iPacketScratch = static_cast<TUint8*>(User::AllocL(iPacketScratchBytes));
            iStats.iPacketScratchBytes = iPacketScratchBytes;
        }
#endif
        if ((video1 || smc) && format.videoBits == 8)
            iVideoIndices = static_cast<TUint8*>(User::AllocL(format.width * format.height));
        Mark(TPlaybackStats::EDisplay, aTrace, aContext);
        iStats.iLastVolume = iOptions ? iOptions->iVolume : 100;
        volatile TInt* zoom = iOptions ? &iOptions->iZoom : (iRender ? &iRender->iZoom : 0);
        iDisplay = CIndexedDisplay::NewL(TSize(format.width, format.height), 0, 0, zoom,
                                         benchmarkView);
        if (format.nativePatterns)
        {
            TUint8 table[AviReader::NativePatternBytes];
            CheckAviL(iVideoReader.ReadNativePatterns(table));
            const PaletteRgb* palette = iDisplay->PaletteColours();
            for (TInt i = 0; i < 256; ++i)
                if (palette[i].red != KStockPaletteRgb[3 * i] ||
                    palette[i].green != KStockPaletteRgb[3 * i + 1] ||
                    palette[i].blue != KStockPaletteRgb[3 * i + 2])
                    User::Leave(KErrNotSupported);
            iDisplay->SetNativePatterns(table);
        }
        if (benchmarkView)
            iBenchmarkView.iForegroundGroup = iDisplay->WindowGroupId();
        if (iRender)
        {
            if (!VerifyPaletteWriters())
                User::Leave(KErrCorrupt);
            for (TInt i = 0; i < CIndexedDisplay::NativePaletteSize; ++i)
            {
                const PaletteRgb& colour = iDisplay->PaletteColours()[i];
                iStats.iPaletteRgb[3 * i] = colour.red;
                iStats.iPaletteRgb[3 * i + 1] = colour.green;
                iStats.iPaletteRgb[3 * i + 2] = colour.blue;
            }
        }
        if (colour)
        {
            const TUint before = User::TickCount();
            const TBool compact = iRender && iRender->iCompact;
            const TUint cacheBytes = compact ? sizeof(PalettePattern) * KColourEntries : sizeof(TColourCache);
            iColourCache = User::AllocL(cacheBytes);
            Mem::FillZ(iColourCache, cacheBytes);
            PalettePattern* patterns = static_cast<PalettePattern*>(iColourCache);
            TUint8* valid = compact ? 0 : reinterpret_cast<TUint8*>(patterns + KColourEntries);
            TUint8* tiles = valid ? valid + KColourEntries : 0;
            iPreparedBytes = iDisplay->ScreenPixels();
            iPrepared = static_cast<TUint8*>(User::AllocL(iPreparedBytes));
            iColour = new(ELeave) PaletteRenderer(iDisplay->PaletteColours(), iDisplay->PaletteIndex(),
                                                  4, patterns, tiles, valid);
            PrimePaletteLUT();
            iStats.iColourBytes = cacheBytes + iPreparedBytes + 2 * format.width * format.height +
                (iVideoIndices ? format.width * format.height : 0) + sizeof(PaletteRenderer);
            iStats.iColourSetupTicks = User::TickCount() - before;
        }
#ifdef CINEMA_NATIVE_PROBE
        if (native && iRender && iRender->iNativePrepared)
        {
            if (!benchmarkView || iRender->iZoom != EFastFull || format.width != 320 || format.height != 240)
                User::Leave(KErrNotSupported);
            iPreparedBytes = 640 * 480;
            iPrepared = static_cast<TUint8*>(User::AllocL(iPreparedBytes));
        }
#endif
        if (iOptions)
            UpdateVideoVisibilityL();
        ResetVideoDecoderL();
        Mark(TPlaybackStats::EAudio, aTrace, aContext);
        iAudio = CPcmAudio::NewL(*this, iStats.iLastVolume);
        iTimer = CPeriodic::NewL(CActive::EPriorityLow);

        Mark(TPlaybackStats::EPrime, aTrace, aContext);
        ReadVideoL();
        if (iVideoEnd)
            User::Leave(KErrCorrupt);
        UploadL();
        if (iRender && iRender->iStartupSettleMs)
        {
            const TUint before = User::TickCount();
            const TInt delay = 1000 * iRender->iStartupSettleMs;
            iTimer->Start(delay, delay, TCallBack(EndStartupSettle, 0));
            CActiveScheduler::Start();
            iTimer->Cancel();
            iStats.iStartupSettleTicks = User::TickCount() - before;
        }
#ifdef CINEMA_NATIVE_PROBE
        if (native && iOptions && iOptions->iZoom == EFastFull &&
            (!iRender || iRender->iNativeDamage) && !UpdateVideoVisibilityL())
        {
            // Present the initial reference frame and verify the LCD before
            // starting the audio clock. Keep it staged for deadline zero.
            const TUint before = User::TickCount();
            PresentFrameL();
            iStats.iPrimePresentTicks = User::TickCount() - before;
        }
#endif

        Mark(TPlaybackStats::EPlayback, aTrace, aContext);
        iStartTick = iLastAdvance = User::TickCount();
        iStats.iStartupTicks = iStartTick - startup;
        FeedAudioL();
        if (!iAudioPending)
            User::Leave(KErrCorrupt);
        iTimer->Start(1, 10000, TCallBack(Tick, this));
        CActiveScheduler::Start();
        iStats.iElapsedTicks = User::TickCount() - iStartTick;
        iTimer->Cancel();
        if (iRender && iColour && iColourHasFrame && iError == KErrNone)
        {
            CompleteColourSurface();
            TUint checksum = 2166136261U;
            const TUint pixels = iColourSize.iWidth * iColourSize.iHeight;
            for (TUint i = 0; i < pixels; ++i)
                checksum = (checksum ^ iPrepared[i]) * 16777619U;
            iStats.iColourChecksum31 = checksum & 0x7fffffffU;
        }
#ifdef CINEMA_NATIVE_PROBE
        if (native && iRender && iColourHasFrame && iError == KErrNone)
        {
            if (iRender->iNativeDamage && iStats.iFramesDecoded == iLastDirtyDecoded)
            {
                iStats.iFinalLcdStatus = iDisplay->VerifyFinalFastIndexed(iFrame, iStride, *iOptions);
                if (iStats.iFinalLcdStatus == KErrCorrupt)
                    User::Leave(KErrCorrupt);
            }
            const TSize drawSize = iDisplay->DrawSize();
            const TUint scale = drawSize.iWidth == 2 * format.width ? 2 : 1;
            TUint checksum = 2166136261U;
            if (iPrepared && scale == 2)
            {
                PrepareNativeDouble();
                for (TUint i = 0; i < iPreparedBytes; ++i)
                    checksum = (checksum ^ iPrepared[i]) * 16777619U;
            }
            else
            {
                for (TUint y = 0; y < scale * format.height; ++y)
                {
                    const TUint8* row = iFrame + (y / scale) * iStride;
                    for (TUint x = 0; x < scale * format.width; ++x)
                        checksum = (checksum ^ row[x / scale]) * 16777619U;
                }
            }
            iStats.iColourChecksum31 = checksum & 0x7fffffffU;
        }
#endif
        iStats.iDriverVolumeCaps = iAudio->VolumeCaps();
        iStats.iDriverVolumeMax = iAudio->MaxDriverVolume();
        iStats.iDriverVolumeStatus = iAudio->DriverVolumeStatus();
        iStats.iDriverVolumeMode = iAudio->DriverVolumeMode();
        iStats.iDriverVolumeValue = iAudio->DriverVolumeValue();
        iAudio->Stop();
        User::LeaveIfError(iError);
        Mark(TPlaybackStats::EDrained, aTrace, aContext);
    }

private:
    void Mark(TPlaybackStats::TStage aStage, TPlaybackStageTrace aTrace, TAny* aContext)
    {
        iStats.iStage = aStage;
        if (aTrace)
            aTrace(aContext, aStage);
    }

    void ResetVideoDecoderL()
    {
        const AviFormat& format = iVideoReader.Format();
        iColourHasFrame = EFalse;
        VideoResult result;
#ifdef CINEMA_NATIVE_PROBE
        if (format.codec == AviNativeTile)
        {
            CheckNativePaletteL();
            iNativePreparedValid = EFalse;
            iStats.iColourBytes = iFrameBytes + NativeTileDecoder::DictionaryBytes + iPreparedBytes;
#ifdef CINEMA_PNT4_PROBE
            iStats.iColourBytes += iPacketScratchBytes;
#endif
            if (static_cast<NativeTileDecoder*>(iDecoder)->Reset(
                    iFrame, format.width, format.height) != VideoOk)
                User::Leave(KErrCorrupt);
            return;
        }
#endif
#ifdef CINEMA_SMC_PROBE
        if (format.codec == AviSmc)
        {
            PaletteRgb palette[256];
            CheckAviL(iVideoReader.ReadVideoPalette(palette));
            static_cast<SmcProbeDecoder*>(iDecoder)->Reset(
                iFrame, iVideoIndices, format.width, format.height, iColour, palette);
            return;
        }
#endif
        if (format.codec == AviMsVideo1)
        {
            PaletteRgb palette[256];
            if (format.videoBits == 8)
                CheckAviL(iVideoReader.ReadVideoPalette(palette));
            MsVideo1Decoder* decoder = static_cast<MsVideo1Decoder*>(iDecoder);
            result = decoder->Reset(iFrame, iFrameBytes, format.width, format.height, iStride,
                                    format.videoBits, iColour, iVideoIndices,
                                    format.width * format.height,
                                    format.videoBits == 8 ? palette : 0);
        }
        else
        {
            CinepakDecoder* decoder = static_cast<CinepakDecoder*>(iDecoder);
            result = iColour ?
                decoder->Reset(iFrame, iFrameBytes, format.width, format.height, iStride, iColour) :
                decoder->ResetIndexed(iFrame, iFrameBytes, format.width, format.height, iStride,
                                      iDisplay->PaletteIndex(), CIndexedDisplay::PaletteEntries);
        }
        if (result != VideoOk)
            User::Leave(KErrNotSupported);
    }

#ifdef CINEMA_NATIVE_PROBE
    void CheckNativePaletteL()
    {
        if (iDisplay->ScreenMode() != EColor256)
            User::Leave(KErrNotSupported);
        const PaletteRgb* palette = iDisplay->PaletteColours();
        for (TInt i = 0; i < CIndexedDisplay::NativePaletteSize; ++i)
            if (palette[i].red != KStockPaletteRgb[3 * i] ||
                palette[i].green != KStockPaletteRgb[3 * i + 1] ||
                palette[i].blue != KStockPaletteRgb[3 * i + 2])
                User::Leave(KErrNotSupported);
        iPaletteGeneration = iDisplay->PaletteGeneration();
    }
#endif

    void PrimePaletteLUT()
    {
        const PaletteRgb* palette = iDisplay->PaletteColours();
        for (TInt i = 0; i < CIndexedDisplay::NativePaletteSize; ++i)
        {
            if (palette[i].red != KStockPaletteRgb[3 * i] ||
                palette[i].green != KStockPaletteRgb[3 * i + 1] ||
                palette[i].blue != KStockPaletteRgb[3 * i + 2])
            {
                iColour->InvalidatePalette();
                return;
            }
        }
        iColour->PrimeMatches(KStockPaletteMatches);
    }

    TBool PrepareColourL()
    {
        TSize size;
        User::LeaveIfError(iDisplay->PrepareSize(size));
        const TInt mode = iOptions ? iOptions->iPaletteMode :
            (iRender ? iRender->iPaletteMode : PaletteNearest);
        const TUint generation = iDisplay->PaletteGeneration();
        if (size == iColourSize && mode == iColourMode && generation == iPaletteGeneration)
            return EFalse;

        const TUint before = User::TickCount();
        const AviFormat& source = iVideoReader.Format();
        const TSize native(source.width, source.height);
        const TSize doubled(2 * source.width, 2 * source.height);
        const TUint scale = size == native ? 1 : (size == doubled ? 2 : 0);
        if (generation != iPaletteGeneration)
            PrimePaletteLUT();
        iColour->Bind(iPrepared, size.iWidth, size.iHeight, size.iWidth, scale,
                      static_cast<PaletteMode>(mode));
        if (iColourHasFrame && iColour->Direct())
            iColour->Render(iFrame, source.width, source.height, iStride);
        iColourSize = size;
        iColourMode = mode;
        iPaletteGeneration = generation;
        iDisplay->InvalidatePrepared();
        iStats.iColourWidth = size.iWidth;
        iStats.iColourHeight = size.iHeight;
        iStats.iColourMode = mode;
        iStats.iColourRebuildTicks += User::TickCount() - before;
        return ETrue;
    }

    void CompleteColourSurface()
    {
        if (!iColour->Direct())
        {
            const AviFormat& source = iVideoReader.Format();
            iColour->Render(iFrame, source.width, source.height, iStride);
        }
    }

    TInt DamageRegions(TRect* regions, TBool direct = EFalse) const
    {
        const VideoDamage& damage = iDecoder->Damage();
        if (damage.full || (!direct && ((iColour && !iColour->Direct()) || !iDisplay->SupportsDamage())))
            return -1;

        TInt count = 0;
        TUint area = 0;
        const AviFormat& format = iVideoReader.Format();
        const TUint bands = format.height / 4;
        const TUint pixels = format.width * format.height;
        // A direct LCD span has much less setup overhead than a server blit.
        // Keyframes can still save writes even when a majority of pixels change.
        const TUint limit = direct && iNativeKey ? pixels - pixels / 8 : pixels / 2;
        for (TUint band = 0; band < bands; ++band)
        {
            if (!damage.right[band])
                continue;
            const TInt left = damage.left[band];
            const TInt right = damage.right[band];
            const TInt top = 4 * band;
            area += 4 * (right - left);
            if (area > limit)
            {
                count = -1; // Changed area is too large for partial blits.
                break;
            }
            if (count && regions[count - 1].iBr.iY == top &&
                regions[count - 1].iTl.iX == left && regions[count - 1].iBr.iX == right)
                regions[count - 1].iBr.iY += 4;
            else if (count == (direct ? VideoDamage::MaxBands :
                                static_cast<TInt>(CIndexedDisplay::MaxDamageRects)))
            {
                count = -1;
                break;
            }
            else
                regions[count++] = TRect(left, top, right, top + 4);
        }
        return count;
    }

    void StageSurfaceL()
    {
        if (iColour)
        {
            PrepareColourL();
            CompleteColourSurface();
            TRect regions[CIndexedDisplay::MaxDamageRects];
            const TInt count = DamageRegions(regions);
            User::LeaveIfError(iDisplay->UploadPrepared(iPrepared, iPreparedBytes, iColourSize.iWidth,
                                                        regions, count));
        }
        else
            User::LeaveIfError(iDisplay->UploadIndexed(iFrame, iFrameBytes, iStride));
    }

    void NoteFailure(TPlaybackStats::TFailure aFailure, TInt aDetail,
                     TUint aOffset = 0, TUint aBytes = 0)
    {
        iStats.iFailure = aFailure;
        iStats.iFailureDetail = aDetail;
        iStats.iFailureOffset = aOffset;
        iStats.iFailureBytes = aBytes;
        iStats.iFailureQueued = iQueued;
        iStats.iFailurePlayed = iSegmentPlayed;
    }

    void NextAudioPacketL()
    {
        AviPacket packet;
        const AviResult result = iAudioReader.Next(packet);
        if (result == AviEnd)
        {
            iAudioEnd = ETrue;
            return;
        }
        if (result != AviOk)
            NoteFailure(TPlaybackStats::EAudioDemux, result);
        CheckAviL(result);
        if (packet.kind == AviAudio)
        {
            iAudioOffset = packet.offset;
            iAudioLeft = packet.size;
        }
    }

    // The cursors advance independently so a future video deadline never
    // blocks refill of audio from the interleaved file.
    void FeedAudioL()
    {
        const TUint capacity = CPcmAudio::SamplesPerBuffer * iBlockAlign;
        TUint length = 0;
        while (length < capacity && !iAudioEnd)
        {
            if (!iAudioLeft)
            {
                NextAudioPacketL();
                if (!iAudioLeft)
                    continue;
            }

            const TUint room = capacity - length;
            const TUint take = iAudioLeft < room ? iAudioLeft : room;
            const TInt error = iAudioSource.ReadExact(iAudioOffset, iPcm + length, take);
            if (error != KErrNone)
                NoteFailure(TPlaybackStats::EAudioRead, error, iAudioOffset, take);
            User::LeaveIfError(error);
            length += take;
            iAudioOffset += take;
            iAudioLeft -= take;
        }
        if (!length)
            return;
        const TUint samples = length / iBlockAlign;
        if (samples > KMaxSamples - iSeekBase - iQueued)
            User::Leave(KErrOverflow);
        const TUint volume = iOptions ? iOptions->iVolume : 100;
        if (volume != iStats.iLastVolume)
        {
            ++iStats.iVolumeChanges;
            iStats.iLastVolume = volume;
        }
        const TInt error = iAudio->Submit(iFormat, TPtrC8(iPcm, length), volume);
        if (error != KErrNone)
            NoteFailure(TPlaybackStats::EAudioSubmit, error);
        User::LeaveIfError(error);
        iAudioPending = ETrue;
        iQueued += samples;
    }

    void BufferComplete(TInt aStatus, TInt aSamples)
    {
        iAudioPending = EFalse;
        if (aStatus != KErrNone)
        {
            NoteFailure(TPlaybackStats::EAudioRequest, aStatus);
            Finish(aStatus);
            return;
        }
        iStats.iAudioAccepted += aSamples;
        iSegmentAccepted += aSamples;
        if (PauseRequested())
            return;
        TRAPD(error, FeedAudioL());
        if (error != KErrNone)
            Finish(error);
    }

    void ReadVideoL()
    {
        TPlaybackFrame* trace = iRender && iStats.iFramesDecoded < iRender->iFrameCapacity ?
            iRender->iFrames + iStats.iFramesDecoded : 0;
        const TUint readStart = trace ? iVideoSource.ReadTicks() : 0;
        AviPacket packet;
        do
        {
            const AviResult result = iVideoReader.Next(packet);
            if (result == AviEnd)
            {
                iVideoEnd = ETrue;
                return;
            }
            if (result != AviOk)
                NoteFailure(TPlaybackStats::EVideoDemux, result);
            CheckAviL(result);
            if (packet.kind == AviPalette)
            {
                if (packet.size > 4 + 256 * 4)
                {
                    NoteFailure(TPlaybackStats::EVideoDecode, VideoInvalid, packet.offset, packet.size);
                    User::Leave(KErrCorrupt);
                }
                const TInt readError = iVideoSource.ReadExact(packet.offset, iPacket, packet.size);
                if (readError != KErrNone)
                    NoteFailure(TPlaybackStats::EVideoRead, readError, packet.offset, packet.size);
                User::LeaveIfError(readError);
                MsVideo1Decoder* decoder = static_cast<MsVideo1Decoder*>(iDecoder);
                const VideoResult palette = decoder->ChangePalette(iPacket, packet.size);
                if (palette != VideoOk)
                {
                    NoteFailure(TPlaybackStats::EVideoDecode, palette, packet.offset, packet.size);
                    User::Leave(KErrCorrupt);
                }
            }
        } while (packet.kind != AviVideo);

        if (packet.size > KMaxPacket)
            User::Leave(KErrTooBig);
        const TInt readError = iVideoSource.ReadExact(packet.offset, iPacket, packet.size);
        if (readError != KErrNone)
            NoteFailure(TPlaybackStats::EVideoRead, readError, packet.offset, packet.size);
        User::LeaveIfError(readError);
        if (iColour)
            PrepareColourL();
#ifdef CINEMA_NATIVE_PROBE
        if (iVideoReader.Format().codec == AviNativeTile &&
            iDisplay->PaletteGeneration() != iPaletteGeneration)
            CheckNativePaletteL();
#endif
        const TUint before = User::TickCount();
        const VideoByte* tileData = iPacket;
        unsigned long tileSize = packet.size;
#ifdef CINEMA_PNT4_PROBE
        TBool packetValid = ETrue;
        if (iPacketScratch)
        {
            packetValid = UnpackNativePacket(tileData, tileSize, iPacketScratch, iPacketScratchBytes);
            iStats.iPacketExpandTicks += User::TickCount() - before;
        }
#else
        const TBool packetValid = ETrue;
#endif
        const VideoResult result = packetValid ? iDecoder->Decode(tileData, tileSize) : VideoInvalid;
        const TUint decodeTicks = User::TickCount() - before;
        iStats.iDecodeTicks += decodeTicks;
        if (result != VideoOk)
        {
            NoteFailure(TPlaybackStats::EVideoDecode, result, packet.offset, packet.size);
            User::Leave(result == VideoUnsupported ? KErrNotSupported : KErrCorrupt);
        }
        iNativeKey = iVideoReader.Format().codec == AviNativeTile && packet.size && iPacket[0] == 1;
        if (trace)
        {
            trace->iBytes = packet.size;
            trace->iKey = iNativeKey;
            trace->iReadTicks = iVideoSource.ReadTicks() - readStart;
            trace->iDecodeTicks = decodeTicks;
        }
        iColourHasFrame = ETrue;
        ++iStats.iFramesDecoded;
    }

    void UploadL()
    {
        iDeferredUpload = iOptions && (iOptions->iWindowedLcd ||
            (iColour ? iDisplay->CanDeferPrepared(*iOptions) : iOptions->iZoom == EFastFull));
        if (iDeferredUpload)
        {
            iStaged = ETrue;
            return;
        }
        const TUint before = User::TickCount();
        StageSurfaceL();
        iStats.iUploadTicks += User::TickCount() - before;
        iStaged = ETrue;
    }

    TUint ClockL()
    {
        const TUint now = User::TickCount();
        if (iAudioDrained)
        {
            // 8,000 / 1,000,000 = 1 / 125 samples per microsecond.
            // Decompose the product to keep the arithmetic within 32 bits.
            const TUint elapsed = now - iDrainTick;
            const TUint perTickCeil = (iStats.iTickUs + 124) / 125;
            if (elapsed > (KMaxSamples - iSeekBase - iSegmentPlayed) / perTickCeil)
                User::Leave(KErrOverflow);
            const TUint remainder = iStats.iTickUs % 125;
            const TUint tail = elapsed * (iStats.iTickUs / 125) +
                (elapsed / 125) * remainder + ((elapsed % 125) * remainder) / 125;
            return iSeekBase + iSegmentPlayed + tail;
        }

        const TInt samples = iAudio->SamplesPlayed();
        if (samples < 0 || static_cast<TUint>(samples) < iSegmentPlayed ||
            static_cast<TUint>(samples) > iQueued)
        {
            NoteFailure(TPlaybackStats::EAudioClock, samples);
            User::Leave(samples < 0 ? samples : KErrCorrupt);
        }
        const TUint played = samples;
        if (played != iSegmentPlayed)
        {
            iStats.iAudioPlayed += played - iSegmentPlayed;
            iSegmentPlayed = played;
            iLastAdvance = now;
        }
        if (iAudioEnd && !iAudioPending && played == iSegmentAccepted)
        {
            iAudioDrained = ETrue;
            iDrainTick = now;
        }
        else if (now - iLastAdvance > 3000000U / iStats.iTickUs)
            User::Leave(KErrTimedOut);
        return iSeekBase + played;
    }

    void AdvanceDeadlineL()
    {
        iStaged = EFalse;
        if (!iVideoClock.Advance())
            User::Leave(KErrOverflow);
    }

#ifdef CINEMA_NATIVE_PROBE
    void PrepareNativeDouble()
    {
        const VideoDamage& damage = iDecoder->Damage();
        const TBool full = !iNativePreparedValid || damage.full;
        for (TUint band = 0; band < 60; ++band)
        {
            const TUint left = full ? 0 : damage.right[band] ? damage.left[band] : 0;
            const TUint right = full ? 320 : damage.right[band];
            if (left == right)
                continue;
            for (TUint y = 4 * band; y < 4 * band + 4; ++y)
            {
                TUint8* dst = iPrepared + 1280 * y + 2 * left;
                iDisplay->WriteDoubledRows(iFrame + y * iStride + left, dst, right - left, 640);
            }
        }
        iNativePreparedValid = ETrue;
    }
#endif

    void PresentFrameL()
    {
        const TBool changed = iColour && PrepareColourL();
        if (iOptions && iOptions->iWindowedLcd && iOptions->iZoom != EFastFull)
        {
            if (iColour)
            {
                CompleteColourSurface();
                User::LeaveIfError(iDisplay->PresentWindowedLcd(iPrepared, iPreparedBytes,
                    iColourSize.iWidth, *iOptions, ETrue));
            }
            else
                User::LeaveIfError(iDisplay->PresentWindowedLcd(iFrame, iFrameBytes,
                    iStride, *iOptions, EFalse));
            iNativePreparedValid = EFalse;
            iDecoder->ClearDamage();
            return;
        }
        if (iDeferredUpload)
        {
            if (!iColour && iOptions->iZoom == EFastFull)
            {
#ifdef CINEMA_NATIVE_PROBE
                if ((!iRender || iRender->iNativeDamage) &&
                    iVideoReader.Format().codec == AviNativeTile)
                {
                    TRect regions[VideoDamage::MaxBands];
                    const TInt count = DamageRegions(regions, ETrue);
                    User::LeaveIfError(iDisplay->PresentFastIndexed(
                        iFrame, iFrameBytes, iStride, *iOptions, regions, count));
                    iLastDirtyDecoded = iStats.iFramesDecoded;
                    iDecoder->ClearDamage();
                    return;
                }
                if (iPrepared)
                {
                    TSize size;
                    User::LeaveIfError(iDisplay->PrepareSize(size));
                    if (size == TSize(640, 480) && iDisplay->CanDeferPrepared(*iOptions))
                    {
                        const TUint before = User::TickCount();
                        PrepareNativeDouble();
                        iStats.iNativeScaleTicks += User::TickCount() - before;
                        User::LeaveIfError(iDisplay->PresentFastPrepared(
                            iPrepared, iPreparedBytes, 640, *iOptions));
                        iDecoder->ClearDamage();
                        return;
                    }
                    iNativePreparedValid = EFalse;
                }
#endif
                User::LeaveIfError(iDisplay->PresentFastIndexed(iFrame, iFrameBytes, iStride, *iOptions));
                iDecoder->ClearDamage();
                return;
            }
            if (iDisplay->CanDeferPrepared(*iOptions))
            {
                CompleteColourSurface();
                User::LeaveIfError(iDisplay->PresentFastPrepared(iPrepared, iPreparedBytes,
                                                                iColourSize.iWidth, *iOptions));
                iDecoder->ClearDamage();
                return;
            }
        }
        if (changed || iDeferredUpload)
            StageSurfaceL();
        if (!iColour && iPrepared)
            iNativePreparedValid = EFalse;
        TRect regions[CIndexedDisplay::MaxDamageRects];
        const TInt count = DamageRegions(regions);
        User::LeaveIfError(iDisplay->PresentDamage(regions, count));
        iDecoder->ClearDamage();
    }

    TBool PauseRequested() const
    {
        return iOptions && (iOptions->iPauseRequested || iOptions->iMenuHold);
    }

    TBool UpdateVideoVisibilityL()
    {
        if (!iOptions)
            return EFalse;

        const TUint request = iOptions->iVisibilityRequest;
        const TInt menu = iOptions->iMenuHold;
        const TBool unfocused = !iDisplay->HasFocusGroup(iOptions->iForegroundGroup);
        const TBool overlay = unfocused && iOptions->iAlwaysOnTop && !(request & 1) &&
            menu != EMenuFull;
        const TBool canvasOnly = iOptions->iCanvasOnly || overlay;
        const TBool layoutChanged = canvasOnly != iCanvasOnly;
        if (unfocused && !iFocusHidden)
            ++iStats.iFocusHides;
        iFocusHidden = unfocused;
        const TBool hidden = (unfocused && !overlay) || (request & 1) || menu == EMenuFull;
        if (!hidden)
            iCanvasOnly = canvasOnly;
        iDisplay->SetPanelAnchor(*iOptions, iCanvasOnly);
        iDisplay->SetBackgroundOverlay(overlay);
        if (layoutChanged && !hidden)
        {
            iDisplay->SetVideoVisible(EFalse);
            if (iColourHasFrame)
            {
                StageSurfaceL();
                iDeferredUpload = EFalse;
            }
        }
        if (menu != iOptions->iMenuApplied)
            iDisplay->SetMenuBehind(menu != EMenuClosed, iOptions->iMenuUiPriority);
        iDisplay->SetVideoVisible(!hidden);
        if (layoutChanged && !hidden && iColourHasFrame)
            User::LeaveIfError(iDisplay->Present());
        iDisplay->SetBlackBorders(iOptions->iBlackBorders);
        if (menu != iOptions->iMenuApplied)
        {
            iDisplay->InvalidatePrepared();
            if (!hidden && !layoutChanged && iColourHasFrame)
            {
                StageSurfaceL();
                iDeferredUpload = EFalse;
                User::LeaveIfError(iDisplay->Present());
            }
            iOptions->iMenuApplied = menu;
        }
        iOptions->iVisibilityApplied = request;
        return hidden;
    }

    void BeginSeekL(TUint aSerial)
    {
        iSeekSerial = aSerial;
        iSeekTarget = iOptions->iSeekTarget;
        if (iSeekTarget > KMaxSamples)
            User::Leave(KErrArgument);
        iAudio->Stop();
        iAudioPending = iAudioEnd = iAudioDrained = EFalse;
        iQueued = iSegmentPlayed = iSegmentAccepted = 0;
        iAudioLeft = 0;
        CheckAviL(iAudioReader.Open(iAudioSource));

        if (iSeekTarget < iVideoClock.Deadline() || iVideoEnd)
        {
            CheckAviL(iVideoReader.Open(iVideoSource));
            const AviFormat& format = iVideoReader.Format();
            if (!iVideoClock.Reset(format.videoRate, format.videoScale))
                User::Leave(KErrCorrupt);
            ResetVideoDecoderL();
            iVideoEnd = iStaged = EFalse;
        }
        iSeeking = ETrue;
        iSeekFrameReady = EFalse;
        iSeekPreviewPending = EFalse;
    }

    void SeekStepL(TBool aHidden)
    {
        if (!iSeekFrameReady)
        {
            // Yield between batches to service visibility, pointer and seek requests.
            for (TInt frame = 0; frame < 4; ++frame)
            {
                if (!iStaged)
                {
                    ReadVideoL();
                    iStaged = !iVideoEnd;
                }
                if (iVideoEnd)
                {
                    if (!iVideoClock.Deadline())
                        User::Leave(KErrCorrupt);
                    iSeekTarget = iVideoClock.Deadline() - 1;
                    iSeekFrameReady = ETrue;
                    break;
                }
                if (iVideoClock.At(iSeekTarget) != PlaybackClock::Drop)
                {
                    iSeekFrameReady = ETrue;
                    break;
                }
                AdvanceDeadlineL();
            }
            if (!iSeekFrameReady)
                return;
            iSeekSkip = iSeekTarget * iBlockAlign;
        }

        for (TInt packet = 0; iSeekSkip && !iAudioEnd && packet < 64; ++packet)
        {
            if (!iAudioLeft)
                NextAudioPacketL();
            const TUint take = iAudioLeft < iSeekSkip ? iAudioLeft : iSeekSkip;
            iAudioLeft -= take;
            iAudioOffset += take;
            iSeekSkip -= take;
        }
        if (iSeekSkip && !iAudioEnd)
            return;

        const TBool hidden = aHidden || UpdateVideoVisibilityL();
        if (!hidden)
        {
            UploadL();
            PresentFrameL();
            ++iStats.iFramesPresented;
        }
        if (!iVideoEnd)
            AdvanceDeadlineL();
        iSeekBase = iSeekTarget;
        iLastAdvance = User::TickCount();
        iPaused = PauseRequested();
        iSeekPreviewPending = hidden && iPaused;
        iPauseTick = iLastAdvance;
        if (!iPaused && !iAudioEnd)
            FeedAudioL();
        iOptions->iPaused = iPaused;
        iOptions->iPlayedSamples = iSeekBase;
        iOptions->iSeekApplied = iSeekSerial;
        iSeeking = EFalse;
        ++iStats.iSeekCount;
    }

    void RecordDecision(TPlaybackFrame::TDecision decision, TUint samples, TUint doneSamples,
                        TUint presentTicks = 0, TUint lcdBytes = 0)
    {
        if (!iRender || !iStats.iFramesDecoded || iStats.iFramesDecoded > iRender->iFrameCapacity)
            return;
        TPlaybackFrame& frame = iRender->iFrames[iStats.iFramesDecoded - 1];
        frame.iDeadline = iVideoClock.Deadline();
        frame.iDecisionSamples = samples;
        frame.iDoneSamples = doneSamples;
        frame.iPresentTicks = presentTicks;
        frame.iLcdBytes = lcdBytes;
        frame.iDecision = decision;
        iStats.iTraceFrames = iStats.iFramesDecoded;
    }

    void PumpL()
    {
        if (iOptions && iOptions->iStopRequested)
        {
            Finish(KErrCancel);
            return;
        }
        const TBool hidden = UpdateVideoVisibilityL();
        if (iOptions && iOptions->iSeekRequest != iSeekSerial)
            BeginSeekL(iOptions->iSeekRequest);
        if (iSeeking)
        {
            SeekStepL(hidden);
            return;
        }
        const TBool pause = PauseRequested();
        if (iPaused)
        {
            if (pause)
            {
                if (!hidden && !iSeekPreviewPending && iColour && iColourHasFrame && PrepareColourL())
                {
                    StageSurfaceL();
                    User::LeaveIfError(iDisplay->Present());
                }
                if (iSeekPreviewPending && !hidden)
                {
                    UploadL();
                    PresentFrameL();
                    iStaged = iSeekPreviewPending = EFalse;
                    ++iStats.iFramesPresented;
                }
                return;
            }
            iSeekPreviewPending = EFalse;
            const TUint now = User::TickCount();
            iLastAdvance = now;
            if (iAudioDrained)
                iDrainTick += now - iPauseTick;
            iPaused = EFalse;
            iOptions->iPaused = EFalse;
        }
        if (!pause && !iAudioPending && !iAudioEnd)
            FeedAudioL();

        TUint samples = ClockL();
        if (iOptions)
            iOptions->iPlayedSamples = samples;
        if (pause && !iAudioPending && iSegmentPlayed == iSegmentAccepted)
        {
            iPaused = ETrue;
            iOptions->iPaused = ETrue;
            iPauseTick = User::TickCount();
            ++iStats.iPauseCount;
            return;
        }
        if (iOptions && iOptions->iMenuHold)
            return;
        if (!iAudioEnd && iSegmentAccepted && iSegmentPlayed == iSegmentAccepted)
            ++iStats.iAudioEmptyObservations;

        if (!iVideoEnd && !iStaged)
        {
            ReadVideoL();
            if (!iVideoEnd)
            {
                samples = ClockL();
                if (iVideoClock.At(samples) == PlaybackClock::Drop)
                {
                    ++iStats.iFramesDropped;
                    RecordDecision(TPlaybackFrame::EDropAfterDecode, samples, samples);
                    AdvanceDeadlineL();
                    return;
                }
                if (!hidden)
                    UploadL();
                else
                    iStaged = iDeferredUpload = ETrue;
                samples = ClockL();
            }
        }

        if (iVideoEnd)
        {
            if (iAudioDrained && samples >= iVideoClock.Deadline())
                Finish(KErrNone);
            return;
        }

        const PlaybackClock::Decision decision = iVideoClock.At(samples);
        if (decision == PlaybackClock::Wait)
            return;
        if (decision == PlaybackClock::Drop)
        {
            ++iStats.iFramesDropped;
            RecordDecision(TPlaybackFrame::EDropAtDeadline, samples, samples);
        }
        else if (hidden || UpdateVideoVisibilityL())
        {
            ++iStats.iFramesHidden;
            RecordDecision(TPlaybackFrame::EHidden, samples, samples);
        }
        else
        {
            const TUint lcdBefore = iDisplay->DirectLcdBytes();
            const TUint before = User::TickCount();
            PresentFrameL();
            const TUint presentTicks = User::TickCount() - before;
            iStats.iPresentTicks += presentTicks;
            ++iStats.iFramesPresented;
            const TUint doneSamples = ClockL();
            const TUint lateness = doneSamples - iVideoClock.Deadline();
            if (lateness > iStats.iMaxLateSamples)
                iStats.iMaxLateSamples = lateness;
            RecordDecision(TPlaybackFrame::EPresented, samples, doneSamples, presentTicks,
                           iDisplay->DirectLcdBytes() - lcdBefore);
        }
        AdvanceDeadlineL();
    }

    static TInt EndStartupSettle(TAny*)
    {
        CActiveScheduler::Stop();
        return EFalse;
    }

    static TInt Tick(TAny* aContext)
    {
        CPlayback& self = *static_cast<CPlayback*>(aContext);
        TRAPD(error, self.PumpL());
        if (error != KErrNone)
            self.Finish(error);
        return error == KErrNone;
    }

    void Finish(TInt aError)
    {
        iError = aError;
        CActiveScheduler::Stop();
    }

    RFile& iFile;
    TPlaybackStats& iStats;
    AviFileSource iVideoSource, iAudioSource;
    AviReader iVideoReader, iAudioReader;
    VideoDecoder* iDecoder;
    PlaybackClock iVideoClock;
    CIndexedDisplay* iDisplay;
    TViewOptions* iOptions;
    TViewOptions iBenchmarkView;
    CPcmAudio* iAudio;
    CPeriodic* iTimer;
    TUint8* iFrame;
    TUint8* iPacket;
#ifdef CINEMA_PNT4_PROBE
    TUint8* iPacketScratch;
    TUint iPacketScratchBytes;
#endif
    TUint8* iVideoIndices;
    TUint8 iPcm[2 * CPcmAudio::SamplesPerBuffer];
    TUint iStride, iFrameBytes;
    TPlaybackRenderOptions* iRender;
    PaletteRenderer* iColour;
    TAny* iColourCache;
    TUint8* iPrepared;
    TUint iPreparedBytes;
    TSize iColourSize;
    TInt iColourMode;
    TUint iPaletteGeneration;
    TBool iColourHasFrame;
    TBool iNativePreparedValid, iNativeKey;
    TUint iLastDirtyDecoded;
    AviOffset iAudioOffset, iAudioLeft;
    TUint iBlockAlign, iQueued, iSegmentPlayed, iSegmentAccepted;
    TUint iSeekBase, iSeekSerial, iSeekTarget, iSeekSkip;
    TUint iStartTick, iLastAdvance, iDrainTick, iPauseTick;
    TInt iError;
    PcmFormat iFormat;
    TBool iAudioEnd, iAudioPending, iAudioDrained, iVideoEnd, iStaged, iDeferredUpload;
    TBool iPaused, iFocusHidden, iCanvasOnly, iSeeking, iSeekFrameReady, iSeekPreviewPending;
};
}

void PlayAviL(RFile& aFile, TPlaybackStats& aStats, TPlaybackStageTrace aTrace,
              TAny* aContext, TViewOptions* aOptions, TPlaybackRenderOptions* aRender)
{
    CPlayback* playback = new(ELeave) CPlayback(aFile, aStats);
    CleanupStack::PushL(playback);
    playback->PlayL(aTrace, aContext, aOptions, aRender);
    CleanupStack::PopAndDestroy();
}
}
