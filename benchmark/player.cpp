#include "avi_playback.h"
#include "indexed_display.h"
#include <e32base.h>

using namespace cinema;

#ifdef CINEMA_SERIAL_RUN
_LIT(KLog, "D:\\CinemaDev\\Result-" CINEMA_SERIAL_RUN ".txt");
_LIT(KSerialInput, "D:\\CinemaDev\\Cinema.avi");
_LIT(KRender, "D:\\CinemaDev\\Render-" CINEMA_SERIAL_RUN ".cfg");
#else
_LIT(KLog, "C:\\CinemaPlay.txt");
_LIT(KRender, "C:\\CinemaRender.cfg");
_LIT(KInputC, "C:\\Cinema.avi");
_LIT(KInputD, "D:\\Cinema.avi");
_LIT(KInputE, "E:\\Cinema.avi");
#endif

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

#ifndef CINEMA_SERIAL_RUN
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
#endif

static void RecordStatsL(RFile& aLog, const TPlaybackStats& aStats)
{
    RecordL(aLog, _L8("failure"), aStats.iFailure);
    RecordL(aLog, _L8("failure_detail"), aStats.iFailureDetail);
    RecordL(aLog, _L8("failure_offset"), aStats.iFailureOffset);
    RecordL(aLog, _L8("failure_bytes"), aStats.iFailureBytes);
    RecordL(aLog, _L8("failure_queued"), aStats.iFailureQueued);
    RecordL(aLog, _L8("failure_played"), aStats.iFailurePlayed);
    RecordL(aLog, _L8("source_width"), aStats.iSourceWidth);
    RecordL(aLog, _L8("source_height"), aStats.iSourceHeight);
    RecordL(aLog, _L8("playback_stage"), aStats.iStage);
    RecordL(aLog, _L8("tick_period_us"), aStats.iTickUs);
    RecordL(aLog, _L8("video_rate"), aStats.iVideoRate);
    RecordL(aLog, _L8("video_scale"), aStats.iVideoScale);
    RecordL(aLog, _L8("pcm_bits"), aStats.iPcmBits);
    RecordL(aLog, _L8("frames_decoded"), aStats.iFramesDecoded);
    RecordL(aLog, _L8("frames_presented"), aStats.iFramesPresented);
    RecordL(aLog, _L8("frames_dropped"), aStats.iFramesDropped);
    RecordL(aLog, _L8("decode_ticks"), aStats.iDecodeTicks);
    RecordL(aLog, _L8("packet_expand_ticks"), aStats.iPacketExpandTicks);
    RecordL(aLog, _L8("packet_scratch_bytes"), aStats.iPacketScratchBytes);
    RecordL(aLog, _L8("upload_ticks"), aStats.iUploadTicks);
    RecordL(aLog, _L8("prepared_copy_bytes"), aStats.iPreparedCopyBytes);
    RecordL(aLog, _L8("partial_uploads"), aStats.iPartialUploads);
    RecordL(aLog, _L8("unchanged_uploads"), aStats.iUnchangedUploads);
    RecordL(aLog, _L8("present_ticks"), aStats.iPresentTicks);
    RecordL(aLog, _L8("native_scale_ticks"), aStats.iNativeScaleTicks);
    RecordL(aLog, _L8("prime_present_ticks"), aStats.iPrimePresentTicks);
    RecordL(aLog, _L8("startup_ticks"), aStats.iStartupTicks);
    RecordL(aLog, _L8("startup_settle_ticks"), aStats.iStartupSettleTicks);
    RecordL(aLog, _L8("direct_lcd_frames"), aStats.iDirectLcdFrames);
    RecordL(aLog, _L8("direct_lcd_bytes"), aStats.iDirectLcdBytes);
    RecordL(aLog, _L8("partial_lcd_frames"), aStats.iPartialLcdFrames);
    RecordL(aLog, _L8("final_lcd_status"), aStats.iFinalLcdStatus);
    RecordL(aLog, _L8("lcd_verification_failures"), aStats.iLcdVerificationFailures);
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

static TBool ReadRenderL(RFs& aFs, TPlaybackRenderOptions& aOptions)
{
    RFile file;
    const TInt status = file.Open(aFs, KRender, EFileRead | EFileShareReadersOnly);
    if (status == KErrNotFound || status == KErrPathNotFound)
        return EFalse;
    User::LeaveIfError(status);
    CleanupClosePushL(file);
    TBuf8<6> data;
    User::LeaveIfError(file.Read(data));
    if (data.Length() < 3 || data.Length() > 5 ||
        (data[0] != '1' && (data[0] < '3' || data[0] > '8')) ||
        data[1] < '0' || data[1] > '3' || (data[2] != '0' && data[2] != '1'))
        User::Leave(KErrArgument);
    aOptions.iZoom = data[0] == '1' ? ENative :
        (data[0] >= '4' && data[0] <= '6') ? EFastFull : EFull;
    aOptions.iPaletteMode = data[1] - '0';
    aOptions.iCompact = data[2] == '1';
    aOptions.iNativePrepared = data[0] == '5';
    aOptions.iNativeDamage = data[0] == '6';
    aOptions.iCompareDisplay = data[0] == '7' || data[0] == '8';
    aOptions.iWindowedLcd = data[0] == '7';
    TInt flag = 3;
    if (flag < data.Length() && data[flag] == 't')
    {
        aOptions.iFrameCapacity = 1024;
        ++flag;
    }
    if (flag < data.Length())
    {
        if (flag + 1 != data.Length() || (data[flag] != '5' && data[flag] != '1'))
            User::Leave(KErrArgument);
        aOptions.iStartupSettleMs = data[flag] == '5' ? 500 : 1000;
    }
    CleanupStack::PopAndDestroy();
    return ETrue;
}

static void RecordFramesL(RFile& aLog, const TPlaybackFrame* aFrames, TUint aCount)
{
    for (TUint i = 0; i < aCount; ++i)
    {
        const TPlaybackFrame& f = aFrames[i];
        const TUint fields[] = { i + 1, f.iDecision, f.iKey, f.iBytes, f.iReadTicks,
            f.iDecodeTicks, f.iPresentTicks, f.iLcdBytes, f.iDeadline, f.iDecisionSamples,
            f.iDoneSamples };
        TBuf8<160> row(_L8("frame="));
        for (TUint column = 0; column < sizeof(fields) / sizeof(fields[0]); ++column)
        {
            if (column)
                row.Append(',');
            row.AppendNum(fields[column]);
        }
        row.Append(_L8("\r\n"));
        User::LeaveIfError(aLog.Write(row));
    }
}

static void FreeFrameTrace(TAny* aFrames)
{
    User::Free(aFrames);
}

static void RecordRenderL(RFile& aLog, const TPlaybackStats& aStats)
{
    RecordL(aLog, _L8("screen_mode"), aStats.iScreenMode);
    RecordL(aLog, _L8("render_width"), aStats.iColourWidth);
    RecordL(aLog, _L8("render_height"), aStats.iColourHeight);
    RecordL(aLog, _L8("render_checksum31"), aStats.iColourChecksum31);
    RecordL(aLog, _L8("palette_mode"), aStats.iColourMode);
    RecordL(aLog, _L8("colour_buffer_bytes"), aStats.iColourBytes);
    RecordL(aLog, _L8("colour_setup_ticks"), aStats.iColourSetupTicks);
    RecordL(aLog, _L8("colour_rebuild_ticks"), aStats.iColourRebuildTicks);
    for (TInt i = 0; i < 256; ++i)
    {
        TBuf8<24> key(_L8("palette_rgb_"));
        key.AppendNum(i);
        const TUint8* rgb = aStats.iPaletteRgb + 3 * i;
        RecordL(aLog, key, (rgb[0] << 16) | (rgb[1] << 8) | rgb[2]);
    }
}

static void RunL()
{
    RFs fs;
    User::LeaveIfError(fs.Connect());
    CleanupClosePushL(fs);
    RFile log;
#ifdef CINEMA_SERIAL_RUN
    User::LeaveIfError(log.Create(fs, KLog, EFileWrite));
#else
    User::LeaveIfError(log.Replace(fs, KLog, EFileWrite));
#endif
    CleanupClosePushL(log);
    RecordL(log, _L8("play_log_version"), 2);
    User::LeaveIfError(log.Flush());

    TPlaybackRenderOptions render = TPlaybackRenderOptions();
    const TBool hasRender = ReadRenderL(fs, render);
    if (render.iFrameCapacity)
    {
        render.iFrames = static_cast<TPlaybackFrame*>(
            User::AllocL(render.iFrameCapacity * sizeof(TPlaybackFrame)));
        CleanupStack::PushL(TCleanupItem(FreeFrameTrace, render.iFrames));
    }
    RFile input;
    TInt drive = 0;
    const TInt preferred = LaunchDrive();
#ifdef CINEMA_SERIAL_RUN
    TInt result = input.Open(fs, KSerialInput, EFileRead | EFileShareReadersOnly);
    if (result == KErrNone)
        drive = 'D';
#else
    TInt result = OpenInput(fs, input, preferred, drive);
#endif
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
        TRAP(result, PlayAviL(input, stats, TraceL, &log, 0, hasRender ? &render : 0));
        CActiveScheduler::Install(0);
        CleanupStack::PopAndDestroy(2); // scheduler, input
        RecordStatsL(log, stats);
        if (stats.iTraceFrames)
            RecordFramesL(log, render.iFrames, stats.iTraceFrames);
        if (hasRender)
            RecordRenderL(log, stats);
    }

    RecordL(log, _L8("play_status"), result);
    RecordL(log, _L8("complete"), 1);
    User::LeaveIfError(log.Flush());
    if (render.iFrameCapacity)
        CleanupStack::PopAndDestroy();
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
