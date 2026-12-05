#ifndef CINEMA_EPOC_AVI_PLAYBACK_H
#define CINEMA_EPOC_AVI_PLAYBACK_H

#include <f32file.h>

namespace cinema
{
struct TViewOptions;

struct TPlaybackStats
{
    enum TStage { EOpen, EAllocate, EDisplay, EAudio, EPrime, EPlayback, EDrained };

    TInt iStage;
    TUint iTickUs, iVideoRate, iVideoScale, iPcmBits;
    TUint iFramesDecoded, iFramesPresented, iFramesDropped, iFramesHidden;
    TUint iDecodeTicks, iUploadTicks, iPresentTicks, iElapsedTicks, iDirectDoubleUploads;
    TUint iPartialPresents, iUnchangedPresents;
    TUint iDirectLcdFrames, iLcdVerificationFailures;
    TUint iFocusHides, iPauseCount, iSeekCount, iVolumeChanges, iLastVolume;
    TInt iDriverVolumeCaps, iDriverVolumeMax, iDriverVolumeStatus;
    TInt iDriverVolumeMode, iDriverVolumeValue;
    TUint iVideoReadTicks, iVideoReadCalls, iVideoCachedBytes;
    TUint iAudioReadTicks, iAudioReadCalls, iAudioCachedBytes;
    TUint iMaxLateSamples, iAudioAccepted, iAudioPlayed, iAudioEmptyObservations;
};

// Requires an installed active scheduler that is not already running.
typedef void (*TPlaybackStageTrace)(TAny* aContext, TPlaybackStats::TStage aStage);
void PlayAviL(RFile& aFile, TPlaybackStats& aStats,
              TPlaybackStageTrace aTrace = 0, TAny* aContext = 0,
              TViewOptions* aOptions = 0);
}

#endif
