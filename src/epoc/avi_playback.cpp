#include "avi_playback.h"

#include <e32hal.h>

#include "avi_file.h"
#include "cinepak.h"
#include "indexed_display.h"
#include "pcm_audio.h"
#include "playback_clock.h"

namespace cinema
{
namespace
{
const TUint KMaxPacket = 256 * 1024;
const TUint KMaxSamples = 0x7fffffffU;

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
          iDisplay(0), iOptions(0), iAudio(0), iTimer(0), iFrame(0), iPacket(0), iStride(0),
          iFrameBytes(0), iAudioOffset(0), iAudioLeft(0), iBlockAlign(0), iQueued(0),
          iSegmentPlayed(0), iSegmentAccepted(0), iSeekBase(0), iSeekSerial(0),
          iSeekTarget(0), iSeekSkip(0), iStartTick(0), iLastAdvance(0), iDrainTick(0), iPauseTick(0), iError(KErrNone),
          iFormat(PcmSigned16LE), iAudioEnd(EFalse), iAudioPending(EFalse),
          iAudioDrained(EFalse), iVideoEnd(EFalse), iStaged(EFalse), iDeferredUpload(EFalse),
          iPaused(EFalse), iFocusHidden(EFalse), iSeeking(EFalse), iSeekFrameReady(EFalse), iSeekPreviewPending(EFalse)
    {
    }

    ~CPlayback()
    {
        delete iTimer;
        delete iAudio;
        if (iDisplay)
        {
            iStats.iDirectDoubleUploads = iDisplay->DirectDoubleUploads();
            iStats.iPartialPresents = iDisplay->PartialPresents();
            iStats.iUnchangedPresents = iDisplay->UnchangedPresents();
            iStats.iDirectLcdFrames = iDisplay->DirectLcdFrames();
            iStats.iLcdVerificationFailures = iDisplay->LcdVerificationFailures();
        }
        delete iDisplay;
        User::Free(iPacket);
        User::Free(iFrame);
        iStats.iVideoReadTicks = iVideoSource.ReadTicks();
        iStats.iVideoReadCalls = iVideoSource.ReadCalls();
        iStats.iVideoCachedBytes = iVideoSource.CachedPayloadBytes();
        iStats.iAudioReadTicks = iAudioSource.ReadTicks();
        iStats.iAudioReadCalls = iAudioSource.ReadCalls();
        iStats.iAudioCachedBytes = iAudioSource.CachedPayloadBytes();
    }

    void PlayL(TPlaybackStageTrace aTrace, TAny* aContext, TViewOptions* aOptions)
    {
        Mark(TPlaybackStats::EOpen, aTrace, aContext);
        TInt fileSize = 0;
        User::LeaveIfError(iFile.Size(fileSize));
        iVideoSource.SetSize(fileSize);
        iAudioSource.SetSize(fileSize);
        CheckAviL(iVideoReader.Open(iVideoSource));
        CheckAviL(iAudioReader.Open(iAudioSource));
        const AviFormat& format = iVideoReader.Format();
        // Initial timestamps for the first supported conversion profile are zero.
        if (format.width > 320 || format.height > 240 ||
            format.videoStart || format.audioStart ||
            !iVideoClock.Reset(format.videoRate, format.videoScale))
            User::Leave(KErrNotSupported);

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

        Mark(TPlaybackStats::EAllocate, aTrace, aContext);
        iStride = format.width;
        iFrameBytes = iStride * format.height;
        iFrame = static_cast<TUint8*>(User::AllocL(iFrameBytes));
        iPacket = static_cast<TUint8*>(User::AllocL(KMaxPacket));
        Mark(TPlaybackStats::EDisplay, aTrace, aContext);
        iOptions = aOptions;
        iStats.iLastVolume = iOptions ? iOptions->iVolume : 100;
        iDisplay = CIndexedDisplay::NewL(TSize(format.width, format.height), 0, 0,
                                          iOptions ? &iOptions->iZoom : 0);
        if (iOptions)
            UpdateVideoVisibility();
        ResetVideoDecoderL();
        Mark(TPlaybackStats::EAudio, aTrace, aContext);
        iAudio = CPcmAudio::NewL(*this, iStats.iLastVolume);
        iTimer = CPeriodic::NewL(CActive::EPriorityLow);

        Mark(TPlaybackStats::EPrime, aTrace, aContext);
        ReadVideoL();
        if (iVideoEnd)
            User::Leave(KErrCorrupt);
        UploadL();

        Mark(TPlaybackStats::EPlayback, aTrace, aContext);
        iStartTick = iLastAdvance = User::TickCount();
        FeedAudioL();
        if (!iAudioPending)
            User::Leave(KErrCorrupt);
        iTimer->Start(1, 10000, TCallBack(Tick, this));
        CActiveScheduler::Start();
        iStats.iElapsedTicks = User::TickCount() - iStartTick;
        iTimer->Cancel();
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
        if (iDecoder.ResetIndexed(iFrame, iFrameBytes, format.width, format.height, iStride,
                                  iDisplay->PaletteIndex(), CIndexedDisplay::PaletteEntries) != CinepakOk)
            User::Leave(KErrNotSupported);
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
            User::LeaveIfError(iAudioSource.ReadExact(iAudioOffset, iPcm + length, take));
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
        User::LeaveIfError(iAudio->Submit(iFormat, TPtrC8(iPcm, length), volume));
        iAudioPending = ETrue;
        iQueued += samples;
    }

    void BufferComplete(TInt aStatus, TInt aSamples)
    {
        iAudioPending = EFalse;
        if (aStatus != KErrNone)
        {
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
        AviPacket packet;
        do
        {
            const AviResult result = iVideoReader.Next(packet);
            if (result == AviEnd)
            {
                iVideoEnd = ETrue;
                return;
            }
            CheckAviL(result);
        } while (packet.kind != AviVideo);

        if (packet.size > KMaxPacket)
            User::Leave(KErrTooBig);
        User::LeaveIfError(iVideoSource.ReadExact(packet.offset, iPacket, packet.size));
        const TUint before = User::TickCount();
        const CinepakResult result = iDecoder.Decode(iPacket, packet.size);
        iStats.iDecodeTicks += User::TickCount() - before;
        if (result != CinepakOk)
            User::Leave(result == CinepakUnsupported ? KErrNotSupported : KErrCorrupt);
        ++iStats.iFramesDecoded;
    }

    void UploadL()
    {
        iDeferredUpload = iOptions && iOptions->iZoom == EFastFull;
        if (iDeferredUpload)
        {
            iStaged = ETrue;
            return;
        }
        const TUint before = User::TickCount();
        User::LeaveIfError(iDisplay->UploadIndexed(iFrame, iFrameBytes, iStride));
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
        User::LeaveIfError(samples);
        const TUint played = samples;
        if (played < iSegmentPlayed || played > iQueued)
            User::Leave(KErrCorrupt);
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

    void PresentFrameL()
    {
        if (iDeferredUpload)
        {
            User::LeaveIfError(iDisplay->PresentFastIndexed(iFrame, iFrameBytes, iStride, *iOptions));
            iDecoder.ClearDamage();
            return;
        }
        const CinepakDamage& damage = iDecoder.Damage();
        if (damage.full || !iDisplay->SupportsDamage())
        {
            User::LeaveIfError(iDisplay->Present());
            iDecoder.ClearDamage();
            return;
        }

        TRect regions[CIndexedDisplay::MaxDamageRects];
        TInt count = 0;
        TUint area = 0;
        const TUint bands = iVideoReader.Format().height / 4;
        for (TUint band = 0; band < bands; ++band)
        {
            if (!damage.right[band])
                continue;
            const TInt left = damage.left[band];
            const TInt right = damage.right[band];
            const TInt top = 4 * band;
            area += 4 * (right - left);
            if (area > iFrameBytes / 2)
            {
                count = -1; // Changed area is too large for partial blits.
                break;
            }
            if (count && regions[count - 1].iBr.iY == top &&
                regions[count - 1].iTl.iX == left && regions[count - 1].iBr.iX == right)
                regions[count - 1].iBr.iY += 4;
            else if (count == CIndexedDisplay::MaxDamageRects)
            {
                count = -1;
                break;
            }
            else
                regions[count++] = TRect(left, top, right, top + 4);
        }
        User::LeaveIfError(iDisplay->PresentDamage(regions, count));
        iDecoder.ClearDamage();
    }

    TBool PauseRequested() const
    {
        return iOptions && iOptions->iPauseRequested;
    }

    TBool UpdateVideoVisibility()
    {
        if (!iOptions)
            return EFalse;

        const TUint request = iOptions->iVisibilityRequest;
        const TBool unfocused = !iDisplay->HasFocusGroup(iOptions->iForegroundGroup);
        if (unfocused && !iFocusHidden)
        {
            ++iStats.iFocusHides;
            if (iOptions->iZoom == EFastFull)
                iOptions->iZoom = EHalf;
        }
        iFocusHidden = unfocused;
        const TBool hidden = unfocused || (request & 1);
        iDisplay->SetPanelAnchor(*iOptions);
        iDisplay->SetVideoVisible(!hidden);
        iDisplay->SetBlackBorders(iOptions->iBlackBorders);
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

        const TBool hidden = aHidden || UpdateVideoVisibility();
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

    void PumpL()
    {
        const TBool hidden = UpdateVideoVisibility();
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
            ++iStats.iFramesDropped;
        else if (hidden || UpdateVideoVisibility())
            ++iStats.iFramesHidden;
        else
        {
            const TUint before = User::TickCount();
            PresentFrameL();
            iStats.iPresentTicks += User::TickCount() - before;
            ++iStats.iFramesPresented;
            const TUint lateness = ClockL() - iVideoClock.Deadline();
            if (lateness > iStats.iMaxLateSamples)
                iStats.iMaxLateSamples = lateness;
        }
        AdvanceDeadlineL();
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
    CinepakDecoder iDecoder;
    PlaybackClock iVideoClock;
    CIndexedDisplay* iDisplay;
    TViewOptions* iOptions;
    CPcmAudio* iAudio;
    CPeriodic* iTimer;
    TUint8* iFrame;
    TUint8* iPacket;
    TUint8 iPcm[2 * CPcmAudio::SamplesPerBuffer];
    TUint iStride, iFrameBytes;
    AviOffset iAudioOffset, iAudioLeft;
    TUint iBlockAlign, iQueued, iSegmentPlayed, iSegmentAccepted;
    TUint iSeekBase, iSeekSerial, iSeekTarget, iSeekSkip;
    TUint iStartTick, iLastAdvance, iDrainTick, iPauseTick;
    TInt iError;
    PcmFormat iFormat;
    TBool iAudioEnd, iAudioPending, iAudioDrained, iVideoEnd, iStaged, iDeferredUpload;
    TBool iPaused, iFocusHidden, iSeeking, iSeekFrameReady, iSeekPreviewPending;
};
}

void PlayAviL(RFile& aFile, TPlaybackStats& aStats, TPlaybackStageTrace aTrace,
              TAny* aContext, TViewOptions* aOptions)
{
    CPlayback* playback = new(ELeave) CPlayback(aFile, aStats);
    CleanupStack::PushL(playback);
    playback->PlayL(aTrace, aContext, aOptions);
    CleanupStack::PopAndDestroy();
}
}
