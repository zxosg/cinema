#include "avi_playback.h"
#include "view_options.h"
#include "trace.h"
#include <e32base.h>

using namespace cinema;

class TWorkerTrace
{
public:
    TWorkerTrace(RFs& aFs, RFile& aLog, const TViewOptions& aView, const TDesC& aPath)
        : iFs(aFs), iLog(aLog), iView(aView), iPath(aPath) {}

    void Write(const TDesC8& aKey, TInt aValue)
    {
        if (!iView.iDebugLogs)
        {
            iLog.Close();
            return;
        }
        if (!iLog.SubSessionHandle())
        {
            OpenTrace(iFs, iLog, _L("C:\\CinemaWorker.txt"));
            if (iLog.SubSessionHandle())
            {
                Trace(iLog, _L8("worker_version"), 330);
                TraceClipPath(iLog, iPath);
            }
        }
        Trace(iLog, aKey, aValue);
    }

private:
    RFs& iFs;
    RFile& iLog;
    const TViewOptions& iView;
    const TDesC& iPath;
};

static void PlaybackTrace(TAny* aContext, TPlaybackStats::TStage aStage)
{
    static_cast<TWorkerTrace*>(aContext)->Write(_L8("playback_stage"), aStage);
}

static void PlayFileL(RFs& fs, RFile& log)
{
    const TCommand selected = RProcess().CommandLine();
    if (!selected.Length())
        User::Leave(KErrArgument);
    RFile input;
    User::LeaveIfError(input.Open(fs, selected, EFileRead | EFileShareReadersOnly));
    CleanupClosePushL(input);

    RChunk options;
    const TInt opened = options.OpenGlobal(KViewOptions, EFalse);
    User::LeaveIfError(opened);
    CleanupClosePushL(options);
    if (options.Size() < static_cast<TInt>(sizeof(TViewOptions)))
        User::Leave(KErrCorrupt);

    CActiveScheduler* scheduler = new(ELeave) CActiveScheduler;
    CleanupStack::PushL(scheduler);
    CActiveScheduler::Install(scheduler);
    TPlaybackStats stats = TPlaybackStats();
    TViewOptions* view = reinterpret_cast<TViewOptions*>(options.Base());
    TWorkerTrace trace(fs, log, *view, selected);
    trace.Write(_L8("command_length"), selected.Length());
    trace.Write(_L8("zoom_initial"), view->iZoom);
    trace.Write(_L8("windowed_lcd_initial"), view->iWindowedLcd);
    if (view->iZoom < EHalf || view->iZoom > EFastFull)
        User::Leave(KErrCorrupt);
    TRAPD(result, PlayAviL(input, stats, PlaybackTrace, &trace, view));
    trace.Write(_L8("clip_bytes"), stats.iSourceBytes);
    trace.Write(_L8("clip_codec"), stats.iSourceCodec);
    trace.Write(_L8("clip_display_dither"), stats.iSourceNativePatterns);
    trace.Write(_L8("clip_video_bits"), stats.iSourceBits);
    trace.Write(_L8("clip_header_frames"), stats.iSourceFrames);
    trace.Write(_L8("clip_video_rate"), stats.iVideoRate);
    trace.Write(_L8("clip_video_scale"), stats.iVideoScale);
    trace.Write(_L8("clip_audio_hz"), stats.iSourceAudioRate);
    trace.Write(_L8("clip_pcm_bits"), stats.iPcmBits);
    trace.Write(_L8("zoom_final"), view->iZoom);
    trace.Write(_L8("windowed_lcd_final"), view->iWindowedLcd);
    trace.Write(_L8("tick_period_us"), stats.iTickUs);
    trace.Write(_L8("frames_decoded"), stats.iFramesDecoded);
    trace.Write(_L8("frames_presented"), stats.iFramesPresented);
    trace.Write(_L8("frames_dropped"), stats.iFramesDropped);
    trace.Write(_L8("frames_hidden"), stats.iFramesHidden);
    trace.Write(_L8("decode_ticks"), stats.iDecodeTicks);
    if (stats.iPacketScratchBytes)
    {
        trace.Write(_L8("packet_expand_ticks"), stats.iPacketExpandTicks);
        trace.Write(_L8("packet_scratch_bytes"), stats.iPacketScratchBytes);
    }
    trace.Write(_L8("upload_ticks"), stats.iUploadTicks);
    trace.Write(_L8("prepared_copy_bytes"), stats.iPreparedCopyBytes);
    trace.Write(_L8("partial_uploads"), stats.iPartialUploads);
    trace.Write(_L8("unchanged_uploads"), stats.iUnchangedUploads);
    trace.Write(_L8("palette_mode"), stats.iColourMode);
    trace.Write(_L8("colour_buffer_bytes"), stats.iColourBytes);
    trace.Write(_L8("colour_rebuild_ticks"), stats.iColourRebuildTicks);
    trace.Write(_L8("direct_double_uploads"), stats.iDirectDoubleUploads);
    trace.Write(_L8("partial_presents"), stats.iPartialPresents);
    trace.Write(_L8("direct_lcd_frames"), stats.iDirectLcdFrames);
    trace.Write(_L8("partial_lcd_frames"), stats.iPartialLcdFrames);
    trace.Write(_L8("direct_lcd_bytes"), stats.iDirectLcdBytes);
    trace.Write(_L8("lcd_verification_failures"), stats.iLcdVerificationFailures);
    trace.Write(_L8("unchanged_presents"), stats.iUnchangedPresents);
    trace.Write(_L8("present_ticks"), stats.iPresentTicks);
    trace.Write(_L8("elapsed_ticks"), stats.iElapsedTicks);
    trace.Write(_L8("video_read_ticks"), stats.iVideoReadTicks);
    trace.Write(_L8("video_read_calls"), stats.iVideoReadCalls);
    trace.Write(_L8("audio_read_ticks"), stats.iAudioReadTicks);
    trace.Write(_L8("audio_read_calls"), stats.iAudioReadCalls);
    trace.Write(_L8("audio_played"), stats.iAudioPlayed);
    trace.Write(_L8("audio_empty_observations"), stats.iAudioEmptyObservations);
    trace.Write(_L8("max_present_late_samples"), stats.iMaxLateSamples);
    trace.Write(_L8("focus_hides"), stats.iFocusHides);
    trace.Write(_L8("pause_count"), stats.iPauseCount);
    trace.Write(_L8("seek_count"), stats.iSeekCount);
    trace.Write(_L8("canvas_drag_updates"), view->iCanvasDragRevision);
    trace.Write(_L8("volume_changes"), stats.iVolumeChanges);
    trace.Write(_L8("volume_final"), stats.iLastVolume);
    trace.Write(_L8("driver_volume_caps"), stats.iDriverVolumeCaps);
    trace.Write(_L8("driver_volume_max"), stats.iDriverVolumeMax);
    trace.Write(_L8("driver_volume_status"), stats.iDriverVolumeStatus);
    trace.Write(_L8("driver_volume_mode"), stats.iDriverVolumeMode);
    trace.Write(_L8("driver_volume_value"), stats.iDriverVolumeValue);
    trace.Write(_L8("failure"), stats.iFailure);
    trace.Write(_L8("failure_detail"), stats.iFailureDetail);
    trace.Write(_L8("failure_offset"), stats.iFailureOffset);
    trace.Write(_L8("failure_bytes"), stats.iFailureBytes);
    trace.Write(_L8("failure_queued"), stats.iFailureQueued);
    trace.Write(_L8("failure_played"), stats.iFailurePlayed);
    trace.Write(_L8("source_width"), stats.iSourceWidth);
    trace.Write(_L8("source_height"), stats.iSourceHeight);
    trace.Write(_L8("worker_result"), result);
    CActiveScheduler::Install(0);
    CleanupStack::PopAndDestroy(3); // scheduler, options, input
    User::LeaveIfError(result);
}

static void RunL()
{
    RFs fs;
    User::LeaveIfError(fs.Connect());
    CleanupClosePushL(fs);
    RFile log;
    CleanupClosePushL(log);
    TRAPD(result, PlayFileL(fs, log));
    CleanupStack::PopAndDestroy(2); // log, fs
    User::LeaveIfError(result);
}

GLDEF_C TInt E32Main()
{
    CTrapCleanup* cleanup = CTrapCleanup::New();
    if (!cleanup)
        return KErrNoMemory;
    TRAPD(result, RunL());
    delete cleanup;
    return result;
}
