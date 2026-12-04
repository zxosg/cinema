#include <e32base.h>
#include <e32hal.h>
#include <f32file.h>
#include <w32std.h>
#include <d32snd.h>

_LIT(KLog, "C:\\CinemaPhase0.txt");
_LIT(KInternal, "C:\\CinemaRead.bin");
_LIT(KCard, "D:\\CinemaRead.bin");
_LIT(KExternal, "E:\\CinemaRead.bin");
const TInt KReadSize = 8192;
const TInt KFileSize = 8 * 1024 * 1024;
const TInt KWidth = 320;
const TInt KHeight = 240;
const TInt KAudioChunk = KAlawSamplesPerSecond / 10;
const TInt KAudioChunks = 100;

static void RecordL(RFile& aLog, const TDesC8& aKey, TInt aValue)
    {
    TBuf8<96> line;
    line.Append(aKey);
    line.Append('=');
    line.AppendNum(aValue);
    line.Append(_L8("\r\n"));
    User::LeaveIfError(aLog.Write(line));
    }

static void MemoryL(RFile& aLog)
    {
    TMemoryInfoV1Buf memory;
    User::LeaveIfError(UserHal::MemoryInfo(memory));
    RecordL(aLog, _L8("ram_total_bytes"), memory().iTotalRamInBytes);
    RecordL(aLog, _L8("ram_free_bytes"), memory().iFreeRamInBytes);
    RecordL(aLog, _L8("ram_max_free_bytes"), memory().iMaxFreeRamInBytes);
    TInt largest = 0;
    const TInt available = User::Heap().Available(largest);
    RecordL(aLog, _L8("heap_available_bytes"), available);
    RecordL(aLog, _L8("heap_largest_free_bytes"), largest);
    }

static void ReadL(RFs& aFs, RFile& aLog, const TDesC& aPath)
    {
    RFile input;
    User::LeaveIfError(input.Open(aFs, aPath, EFileRead | EFileShareReadersOnly));
    CleanupClosePushL(input);
    TInt size = 0;
    User::LeaveIfError(input.Size(size));
    if (size != KFileSize)
        User::Leave(KErrCorrupt);

    HBufC8* storage = HBufC8::NewLC(KReadSize);
    TPtr8 buffer = storage->Des();
    for (TInt pass = 0; pass < 2; ++pass)
        {
        TInt offset = 0;
        User::LeaveIfError(input.Seek(ESeekStart, offset));
        TInt total = 0;
        const TUint start = User::TickCount();
        while (total < size)
            {
            User::LeaveIfError(input.Read(buffer));
            if (!buffer.Length())
                User::Leave(KErrCorrupt);
            total += buffer.Length();
            }
        const TUint ticks = User::TickCount() - start;
        RecordL(aLog, _L8("read_pass"), pass + 1);
        RecordL(aLog, _L8("read_bytes"), total);
        RecordL(aLog, _L8("read_ticks"), ticks);
        }
    CleanupStack::PopAndDestroy(2); // storage, input
    }

static void TimersL(RFile& aLog)
    {
    RTimer timer;
    User::LeaveIfError(timer.CreateLocal());
    CleanupClosePushL(timer);
    const TInt delays[] = {10000, 66667, 83333};
    for (TInt test = 0; test < 3; ++test)
        {
        const TInt samples = 30;
        TInt minimum = KMaxTInt;
        TInt maximum = 0;
        TInt total = 0;
        for (TInt sample = 0; sample < samples; ++sample)
            {
            TRequestStatus status;
            const TUint start = User::TickCount();
            timer.After(status, delays[test]);
            User::WaitForRequest(status);
            const TInt ticks = User::TickCount() - start;
            User::LeaveIfError(status.Int());
            if (ticks < minimum)
                minimum = ticks;
            if (ticks > maximum)
                maximum = ticks;
            total += ticks;
            }
        RecordL(aLog, _L8("timer_requested_us"), delays[test]);
        RecordL(aLog, _L8("timer_samples"), samples);
        RecordL(aLog, _L8("timer_min_ticks"), minimum);
        RecordL(aLog, _L8("timer_max_ticks"), maximum);
        RecordL(aLog, _L8("timer_total_ticks"), total);
        }
    CleanupStack::PopAndDestroy();
    }

static TUint PatternColor(TInt aColor)
    {
    return (aColor << 11) | ((31 - aColor) << 6) | aColor;
    }

static void DisplayPassL(RFile& aLog, RWsSession& aWs, CWsScreenDevice& aScreen,
                         RBackedUpWindow& aWindow, CWindowGc& aGc, TDisplayMode aMode)
    {
    CWsBitmap* bitmap = new(ELeave) CWsBitmap(aWs);
    CleanupStack::PushL(bitmap);
    User::LeaveIfError(bitmap->Create(TSize(KWidth, KHeight), aMode));
    const TInt rowSize = CFbsBitmap::ScanLineLength(KWidth, aMode);
    HBufC8* rowStorage = HBufC8::NewLC(rowSize);
    TPtr8 row = rowStorage->Des();
    row.SetLength(rowSize);
    row.FillZ();
    aWs.Flush();

    // Map the same RGB565 pattern into the SDK's default indexed palette.
    const TBool indexed = aMode == EColor256;
    TUint8 indices[32];
    if (indexed)
        {
        CPalette* palette = CPalette::NewDefaultL(EColor256);
        CleanupStack::PushL(palette);
        for (TInt color = 0; color < 32; ++color)
            indices[color] = palette->NearestIndex(TRgb::Color64K(PatternColor(color)));
        CleanupStack::PopAndDestroy();
        }

    RecordL(aLog, _L8("bitmap_mode"), aMode);
    RecordL(aLog, _L8("bitmap_row_bytes"), rowSize);
    User::LeaveIfError(aLog.Flush());

    const TInt frames = 180;
    TUint patternTicks = 0;
    TUint uploadTicks = 0;
    TUint blitTicks = 0;
    TUint readbackTicks = 0;
    TInt pixelChanges = 0;
    TUint32 previousPixel = 0;
    const TUint start = User::TickCount();
    for (TInt frame = 0; frame < frames; ++frame)
        {
        const TUint patternStart = User::TickCount();
        for (TInt x = 0; x < KWidth; ++x)
            {
            const TInt color = (x + frame) & 31;
            if (indexed)
                row[x] = indices[color];
            else
                {
                const TUint pixel = PatternColor(color);
                row[2 * x] = pixel & 255;
                row[2 * x + 1] = pixel >> 8;
                }
            }
        const TUint uploadStart = User::TickCount();
        for (TInt y = 0; y < KHeight; ++y)
            bitmap->SetScanLine(row, y);
        const TUint blitStart = User::TickCount();
        const TPoint origin(0, 0);
        aGc.Activate(aWindow);
        aGc.BitBlt(origin, bitmap);
        aGc.Deactivate();
        aWindow.UpdateScreen();
        aWs.Flush();
        // Keep a per-frame round trip and sample the screen, as in version 2.
        const TUint readbackStart = User::TickCount();
        TRgb pixel;
        aScreen.GetPixel(pixel, origin);
        const TUint frameEnd = User::TickCount();
        patternTicks += uploadStart - patternStart;
        uploadTicks += blitStart - uploadStart;
        blitTicks += readbackStart - blitStart;
        readbackTicks += frameEnd - readbackStart;
        if (frame && pixel.Value() != previousPixel)
            ++pixelChanges;
        previousPixel = pixel.Value();
        }
    const TUint ticks = User::TickCount() - start;
    RecordL(aLog, _L8("display_frames"), frames);
    RecordL(aLog, _L8("display_ticks"), ticks);
    RecordL(aLog, _L8("display_pixel_changes"), pixelChanges);
    RecordL(aLog, _L8("display_pattern_ticks"), patternTicks);
    RecordL(aLog, _L8("display_upload_ticks"), uploadTicks);
    RecordL(aLog, _L8("display_blit_flush_ticks"), blitTicks);
    RecordL(aLog, _L8("display_readback_ticks"), readbackTicks);
    User::After(750000); // Leave the test pattern visible outside the timed interval.
    CleanupStack::PopAndDestroy(2); // row, bitmap
    }

static void DisplayL(RFile& aLog)
    {
    RWsSession ws;
    User::LeaveIfError(ws.Connect());
    CleanupClosePushL(ws);
    CWsScreenDevice* screen = new(ELeave) CWsScreenDevice(ws);
    CleanupStack::PushL(screen);
    User::LeaveIfError(screen->Construct());
    const TDisplayMode mode = screen->DisplayMode();
    const TSize screenSize = screen->SizeInPixels();
    RecordL(aLog, _L8("screen_mode"), mode);
    RecordL(aLog, _L8("screen_width"), screenSize.iWidth);
    RecordL(aLog, _L8("screen_height"), screenSize.iHeight);
    if (!TDisplayModeUtils::IsDisplayModeColor(mode) ||
        screenSize.iWidth < KWidth || screenSize.iHeight < KHeight)
        User::Leave(KErrNotSupported);

    RWindowGroup group(ws);
    User::LeaveIfError(group.Construct(1, EFalse));
    CleanupClosePushL(group);
    RBackedUpWindow window(ws);
    User::LeaveIfError(window.Construct(group, mode, 2));
    CleanupClosePushL(window);
    const TSize size(KWidth, KHeight);
    const TPoint origin(0, 0);
    User::LeaveIfError(window.SetExtentErr(origin, size));
    window.MaintainBackup(); // Required by UpdateScreen().
    window.Activate();
    group.SetOrdinalPosition(0);

    CWindowGc* gc = 0;
    User::LeaveIfError(screen->CreateContext(gc));
    CleanupStack::PushL(gc);
    TRAPD(rgbError, DisplayPassL(aLog, ws, *screen, window, *gc, EColor64K));
    RecordL(aLog, _L8("display_rgb565_status"), rgbError);
    User::LeaveIfError(aLog.Flush());
    TRAPD(indexedError, DisplayPassL(aLog, ws, *screen, window, *gc, EColor256));
    RecordL(aLog, _L8("display_indexed_status"), indexedError);
    CleanupStack::PopAndDestroy(5); // GC, window, group, screen, ws
    User::LeaveIfError(rgbError);
    User::LeaveIfError(indexedError);
    }

static void AudioL(RFile& aLog)
    {
    RTimer timer;
    User::LeaveIfError(timer.CreateLocal());
    CleanupClosePushL(timer);
    RDevSound sound;
    User::LeaveIfError(sound.Open());
    CleanupClosePushL(sound);
    TSoundCaps caps;
    sound.Caps(caps);
    RecordL(aLog, _L8("sound_services"), caps().iService);
    RecordL(aLog, _L8("sound_max_frequency"), caps().iMaxFrequency);
    if (!(caps().iService & KCapsPlayAlawDataAvailable))
        User::Leave(KErrNotSupported);

    TSoundConfig config;
    sound.Config(config);
    config().iAlawBufferSize = 4 * KAudioChunk;
    User::LeaveIfError(sound.SetConfig(config));
    User::LeaveIfError(sound.PreparePlayAlawBuffer());
    sound.Config(config);
    RecordL(aLog, _L8("sound_buffer_bytes"), config().iAlawBufferSize);

    // Low-amplitude 400 Hz square wave, pre-encoded as G.711 A-law.
    TBuf8<KAudioChunk> data;
    for (TInt i = 0; i < KAudioChunk; ++i)
        data.Append(i % 20 < 10 ? 0xC5 : 0x45);

    TInt completed = 0;
    TInt error = KErrNone;
    TInt maxRequestTicks = 0;
    sound.ResetBytesPlayed();
    const TUint start = User::TickCount();
    for (; completed < KAudioChunks; ++completed)
        {
        TRequestStatus write;
        TRequestStatus timeout;
        const TUint requestStart = User::TickCount();
        sound.PlayAlawData(write, data);
        timer.After(timeout, 2000000);
        User::WaitForRequest(write, timeout);
        if (write == KRequestPending)
            {
            sound.PlayCancel();
            User::WaitForRequest(write);
            error = KErrTimedOut;
            break;
            }
        // Drain the timer completion, including when both requests finished.
        timer.Cancel();
        User::WaitForRequest(timeout);
        error = write.Int();
        const TInt ticks = User::TickCount() - requestStart;
        if (ticks > maxRequestTicks)
            maxRequestTicks = ticks;
        if (error != KErrNone)
            break;
        }
    const TUint submitTicks = User::TickCount() - start;
    const TInt expected = completed * KAudioChunk;
    const TInt bytesAtSubmit = sound.BytesPlayed();
    TInt played = bytesAtSubmit;
    if (error == KErrNone)
        {
        for (TInt poll = 0; poll < 40 && played < expected; ++poll)
            {
            User::After(50000);
            played = sound.BytesPlayed();
            }
        if (played < expected)
            error = KErrTimedOut;
        }
    const TUint drainTicks = User::TickCount() - start;
    sound.FlushPlayBuffer();
    CleanupStack::PopAndDestroy(2); // sound, timer
    RecordL(aLog, _L8("sound_rate_hz"), KAlawSamplesPerSecond);
    RecordL(aLog, _L8("sound_completed_requests"), completed);
    RecordL(aLog, _L8("sound_submitted_bytes"), expected);
    RecordL(aLog, _L8("sound_played_at_submit_bytes"), bytesAtSubmit);
    RecordL(aLog, _L8("sound_played_bytes"), played);
    RecordL(aLog, _L8("sound_submit_ticks"), submitTicks);
    RecordL(aLog, _L8("sound_drain_ticks"), drainTicks);
    RecordL(aLog, _L8("sound_max_request_ticks"), maxRequestTicks);
    User::LeaveIfError(error);
    }

static void RunL()
    {
    RFs fs;
    User::LeaveIfError(fs.Connect());
    CleanupClosePushL(fs);
    RFile log;
    User::LeaveIfError(log.Replace(fs, KLog, EFileWrite));
    CleanupClosePushL(log);
    RecordL(log, _L8("phase0_log_version"), 4);
    TTimeIntervalMicroSeconds32 period;
    const TInt tickError = UserHal::TickPeriod(period);
    RecordL(log, _L8("tick_period_status"), tickError);
    if (tickError == KErrNone)
        RecordL(log, _L8("tick_period_us"), period.Int());

    TRAPD(memory, MemoryL(log));
    RecordL(log, _L8("memory_status"), memory);
    RecordL(log, _L8("read_drive"), 'C');
    TRAPD(internal, ReadL(fs, log, KInternal));
    RecordL(log, _L8("read_status"), internal);
    RecordL(log, _L8("read_drive"), 'D');
    TRAPD(card, ReadL(fs, log, KCard));
    RecordL(log, _L8("read_status"), card);
    RecordL(log, _L8("read_drive"), 'E');
    TRAPD(external, ReadL(fs, log, KExternal));
    RecordL(log, _L8("read_status"), external);
    User::LeaveIfError(log.Flush());

    TRAPD(timers, TimersL(log));
    RecordL(log, _L8("timer_status"), timers);
    User::LeaveIfError(log.Flush());
    TRAPD(display, DisplayL(log));
    RecordL(log, _L8("display_status"), display);
    User::LeaveIfError(log.Flush());
    TRAPD(audio, AudioL(log));
    RecordL(log, _L8("sound_status"), audio);
    RecordL(log, _L8("complete"), 1);
    User::LeaveIfError(log.Flush());
    CleanupStack::PopAndDestroy(2); // log, fs
    }

GLDEF_C TInt E32Main()
    {
    CTrapCleanup* cleanup = CTrapCleanup::New();
    if (!cleanup)
        return KErrNoMemory;
    TRAPD(error, RunL());
    delete cleanup;
    return error;
    }
