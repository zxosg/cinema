#include "avi_playback.h"
#include "view_options.h"
#include "trace.h"
#include <e32base.h>

using namespace cinema;

static void PlaybackTrace(TAny* aContext, TPlaybackStats::TStage aStage)
{
    Trace(*static_cast<RFile*>(aContext), _L8("playback_stage"), aStage);
}

static void PlayFileL(RFs& fs, RFile& log)
{
    const TCommand selected = RProcess().CommandLine();
    Trace(log, _L8("command_length"), selected.Length());
    if (!selected.Length())
        User::Leave(KErrArgument);
    RFile input;
    User::LeaveIfError(input.Open(fs, selected, EFileRead | EFileShareReadersOnly));
    CleanupClosePushL(input);

    Trace(log, _L8("open_options"));
    RChunk options;
    const TInt opened = options.OpenGlobal(KViewOptions, EFalse);
    Trace(log, _L8("options_status"), opened);
    User::LeaveIfError(opened);
    CleanupClosePushL(options);
    if (options.Size() < static_cast<TInt>(sizeof(TViewOptions)))
        User::Leave(KErrCorrupt);

    CActiveScheduler* scheduler = new(ELeave) CActiveScheduler;
    CleanupStack::PushL(scheduler);
    CActiveScheduler::Install(scheduler);
    TPlaybackStats stats = TPlaybackStats();
    TViewOptions* view = reinterpret_cast<TViewOptions*>(options.Base());
    Trace(log, _L8("zoom_initial"), view->iZoom);
    if (view->iZoom < EHalf || view->iZoom > EFastFull)
        User::Leave(KErrCorrupt);
    TRAPD(result, PlayAviL(input, stats, PlaybackTrace, &log, view));
    Trace(log, _L8("zoom_final"), view->iZoom);
    Trace(log, _L8("tick_period_us"), stats.iTickUs);
    Trace(log, _L8("frames_decoded"), stats.iFramesDecoded);
    Trace(log, _L8("frames_presented"), stats.iFramesPresented);
    Trace(log, _L8("frames_dropped"), stats.iFramesDropped);
    Trace(log, _L8("frames_hidden"), stats.iFramesHidden);
    Trace(log, _L8("upload_ticks"), stats.iUploadTicks);
    Trace(log, _L8("direct_double_uploads"), stats.iDirectDoubleUploads);
    Trace(log, _L8("partial_presents"), stats.iPartialPresents);
    Trace(log, _L8("direct_lcd_frames"), stats.iDirectLcdFrames);
    Trace(log, _L8("lcd_verification_failures"), stats.iLcdVerificationFailures);
    Trace(log, _L8("unchanged_presents"), stats.iUnchangedPresents);
    Trace(log, _L8("present_ticks"), stats.iPresentTicks);
    Trace(log, _L8("elapsed_ticks"), stats.iElapsedTicks);
    Trace(log, _L8("audio_played"), stats.iAudioPlayed);
    Trace(log, _L8("focus_hides"), stats.iFocusHides);
    Trace(log, _L8("pause_count"), stats.iPauseCount);
    Trace(log, _L8("seek_count"), stats.iSeekCount);
    Trace(log, _L8("canvas_drag_updates"), view->iCanvasDragRevision);
    Trace(log, _L8("volume_changes"), stats.iVolumeChanges);
    Trace(log, _L8("volume_final"), stats.iLastVolume);
    Trace(log, _L8("driver_volume_caps"), stats.iDriverVolumeCaps);
    Trace(log, _L8("driver_volume_max"), stats.iDriverVolumeMax);
    Trace(log, _L8("driver_volume_status"), stats.iDriverVolumeStatus);
    Trace(log, _L8("driver_volume_mode"), stats.iDriverVolumeMode);
    Trace(log, _L8("driver_volume_value"), stats.iDriverVolumeValue);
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
    log.Replace(fs, _L("C:\\CinemaWorker.txt"), EFileWrite);
    CleanupClosePushL(log);
    Trace(log, _L8("worker_version"), 313);
    TRAPD(result, PlayFileL(fs, log));
    Trace(log, _L8("worker_result"), result);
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
