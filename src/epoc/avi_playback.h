#ifndef CINEMA_EPOC_AVI_PLAYBACK_H
#define CINEMA_EPOC_AVI_PLAYBACK_H

#include <f32file.h>

namespace cinema
{
struct TViewOptions;

struct TPlaybackFrame
{
    enum TDecision { EPresented = 1, EDropAfterDecode, EDropAtDeadline, EHidden };
    TUint iBytes, iKey, iReadTicks, iDecodeTicks, iPresentTicks, iLcdBytes;
    TUint iDeadline, iDecisionSamples, iDoneSamples, iDecision;
};

// Standalone playback benchmark options. The worker takes live settings
// from TViewOptions instead.
struct TPlaybackRenderOptions
{
    TInt iZoom, iPaletteMode;
    TBool iCompact;
    TBool iNativePrepared, iNativeDamage;
    TBool iCompareDisplay;
    TBool iWindowedLcd;
    TPlaybackFrame* iFrames;
    TUint iFrameCapacity;
    TInt iStartupSettleMs;
};

struct TPlaybackStats
{
    enum TStage { EOpen, EAllocate, EDisplay, EAudio, EPrime, EPlayback, EDrained };

    enum TFailure { ENoFailure, EVideoDemux, EVideoRead, EVideoDecode,
                    EAudioDemux, EAudioRead, EAudioSubmit, EAudioRequest, EAudioClock };
    TInt iFailure, iFailureDetail;
    TUint iFailureOffset, iFailureBytes, iFailureQueued, iFailurePlayed;
    TUint iSourceWidth, iSourceHeight;
    TUint iSourceBytes, iSourceCodec, iSourceBits, iSourceFrames, iSourceAudioRate;
    TUint iSourceNativePatterns;
    TUint iPacketExpandTicks, iPacketScratchBytes;

    TInt iStage;
    TUint iTickUs, iVideoRate, iVideoScale, iPcmBits;
    TUint iFramesDecoded, iFramesPresented, iFramesDropped, iFramesHidden;
    TUint iTraceFrames;
    TUint iDecodeTicks, iUploadTicks, iPresentTicks, iElapsedTicks, iDirectDoubleUploads;
    TUint iNativeScaleTicks, iPrimePresentTicks;
    TUint iStartupTicks, iStartupSettleTicks;
    TUint iPartialPresents, iUnchangedPresents;
    TUint iPreparedCopyBytes, iPartialUploads, iUnchangedUploads;
    TUint iDirectLcdFrames, iLcdVerificationFailures;
    TUint iDirectLcdBytes, iPartialLcdFrames;
    TInt iFinalLcdStatus;
    TUint iFocusHides, iPauseCount, iSeekCount, iVolumeChanges, iLastVolume;
    TInt iDriverVolumeCaps, iDriverVolumeMax, iDriverVolumeStatus;
    TInt iDriverVolumeMode, iDriverVolumeValue;
    TUint iVideoReadTicks, iVideoReadCalls, iVideoCachedBytes;
    TUint iAudioReadTicks, iAudioReadCalls, iAudioCachedBytes;
    TUint iColourBytes, iColourSetupTicks, iColourRebuildTicks;
    TUint iColourWidth, iColourHeight, iColourChecksum31;
    TInt iColourMode, iScreenMode;
    TUint8 iPaletteRgb[256 * 3];
    TUint iMaxLateSamples, iAudioAccepted, iAudioPlayed, iAudioEmptyObservations;
};

// Requires an installed active scheduler that is not already running.
typedef void (*TPlaybackStageTrace)(TAny* aContext, TPlaybackStats::TStage aStage);
void PlayAviL(RFile& aFile, TPlaybackStats& aStats,
              TPlaybackStageTrace aTrace = 0, TAny* aContext = 0,
              TViewOptions* aOptions = 0, TPlaybackRenderOptions* aRender = 0);
}

#endif
