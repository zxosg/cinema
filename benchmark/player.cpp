#include "avi_playback.h"
#include <e32base.h>

using namespace cinema;

_LIT(KLog, "C:\\CinemaPlay.txt");
_LIT(KInputC, "C:\\Cinema.avi");
_LIT(KInputD, "D:\\Cinema.avi");
_LIT(KInputE, "E:\\Cinema.avi");

static void RecordL(RFile& aLog, const TDesC8& aKey, TInt aValue)
{
    TBuf8<96> line;
    line.Append(aKey);
    line.Append('=');
    line.AppendNum(aValue);
    line.Append(_L8("\r\n"));
    User::LeaveIfError(aLog.Write(line));
}

static void TraceL(TAny* aContext, TPlaybackStats::TStage aStage)
{
    RFile& log = *static_cast<RFile*>(aContext);
    RecordL(log, _L8("stage_entered"), aStage);
    User::LeaveIfError(log.Flush());
}

static TInt LaunchDrive()
{
    const TFileName image = RProcess().FileName();
    if (image.Length() < 2 || image[1] != ':')
        return 0;
    const TInt letter = image[0];
    return letter >= 'a' && letter <= 'z' ? letter - 'a' + 'A' : letter;
}

static TInt OpenInput(RFs& aFs, RFile& aFile, TInt aPreferred, TInt& aDrive)
{
    const TDesC* paths[] = { &KInputC(), &KInputD(), &KInputE() };
    TInt order[] = { 0, 1, 2 };
    if (aPreferred == 'D')
    {
        order[0] = 1;
        order[1] = 0;
    }
    else if (aPreferred == 'E')
    {
        order[0] = 2;
        order[1] = 0;
        order[2] = 1;
    }

    for (TInt attempt = 0; attempt < 3; ++attempt)
    {
        const TInt index = order[attempt];
        const TInt result = aFile.Open(aFs, *paths[index], EFileRead | EFileShareReadersOnly);
        if (result == KErrNotFound || result == KErrPathNotFound || result == KErrNotReady)
            continue;
        aDrive = 'C' + index;
        return result;
    }
    return KErrNotFound;
}

static void RecordStatsL(RFile& aLog, const TPlaybackStats& aStats)
{
    RecordL(aLog, _L8("playback_stage"), aStats.iStage);
    RecordL(aLog, _L8("tick_period_us"), aStats.iTickUs);
    RecordL(aLog, _L8("video_rate"), aStats.iVideoRate);
    RecordL(aLog, _L8("video_scale"), aStats.iVideoScale);
    RecordL(aLog, _L8("pcm_bits"), aStats.iPcmBits);
    RecordL(aLog, _L8("frames_decoded"), aStats.iFramesDecoded);
    RecordL(aLog, _L8("frames_presented"), aStats.iFramesPresented);
    RecordL(aLog, _L8("frames_dropped"), aStats.iFramesDropped);
    RecordL(aLog, _L8("decode_ticks"), aStats.iDecodeTicks);
    RecordL(aLog, _L8("upload_ticks"), aStats.iUploadTicks);
    RecordL(aLog, _L8("present_ticks"), aStats.iPresentTicks);
    RecordL(aLog, _L8("elapsed_ticks"), aStats.iElapsedTicks);
    RecordL(aLog, _L8("video_read_ticks"), aStats.iVideoReadTicks);
    RecordL(aLog, _L8("video_read_calls"), aStats.iVideoReadCalls);
    RecordL(aLog, _L8("video_cached_payload_bytes"), aStats.iVideoCachedBytes);
    RecordL(aLog, _L8("audio_read_ticks"), aStats.iAudioReadTicks);
    RecordL(aLog, _L8("audio_read_calls"), aStats.iAudioReadCalls);
    RecordL(aLog, _L8("audio_cached_payload_bytes"), aStats.iAudioCachedBytes);
    RecordL(aLog, _L8("max_present_late_samples"), aStats.iMaxLateSamples);
    RecordL(aLog, _L8("audio_accepted"), aStats.iAudioAccepted);
    RecordL(aLog, _L8("audio_played"), aStats.iAudioPlayed);
    RecordL(aLog, _L8("audio_empty_observations"), aStats.iAudioEmptyObservations);
}

static void RunL()
{
    RFs fs;
    User::LeaveIfError(fs.Connect());
    CleanupClosePushL(fs);
    RFile log;
    User::LeaveIfError(log.Replace(fs, KLog, EFileWrite));
    CleanupClosePushL(log);
    RecordL(log, _L8("play_log_version"), 2);
    User::LeaveIfError(log.Flush());

    RFile input;
    TInt drive = 0;
    const TInt preferred = LaunchDrive();
    TInt result = OpenInput(fs, input, preferred, drive);
    RecordL(log, _L8("launch_drive"), preferred);
    RecordL(log, _L8("input_drive"), drive);
    RecordL(log, _L8("input_open_status"), result);
    User::LeaveIfError(log.Flush());
    if (result == KErrNone)
    {
        CleanupClosePushL(input);
        CActiveScheduler* scheduler = new(ELeave) CActiveScheduler;
        CleanupStack::PushL(scheduler);
        CActiveScheduler::Install(scheduler);
        TPlaybackStats stats = TPlaybackStats();
        TRAP(result, PlayAviL(input, stats, TraceL, &log));
        CActiveScheduler::Install(0);
        CleanupStack::PopAndDestroy(2); // scheduler, input
        RecordStatsL(log, stats);
    }

    RecordL(log, _L8("play_status"), result);
    RecordL(log, _L8("complete"), 1);
    User::LeaveIfError(log.Flush());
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
