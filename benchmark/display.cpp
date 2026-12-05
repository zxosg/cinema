#include "indexed_display.h"

#include <e32hal.h>
#include <f32file.h>

using cinema::CIndexedDisplay;

_LIT(KDisplayLog, "C:\\CinemaDisplay.txt");
const TInt KWidth = 320;
const TInt KHeight = 240;
const TInt KFrames = 180;
const TUint KStride = 3 * KWidth + 4;

static void RecordL(RFile& aLog, const TDesC8& aKey, TInt aValue)
{
    TBuf8<96> line;
    line.Append(aKey);
    line.Append('=');
    line.AppendNum(aValue);
    line.Append(_L8("\r\n"));
    User::LeaveIfError(aLog.Write(line));
}

static void TraceL(TAny* aContext, const TDesC8& aStage)
{
    RFile& log = *static_cast<RFile*>(aContext);
    TBuf8<96> line;
    line.Append(_L8("stage="));
    line.Append(aStage);
    line.Append(_L8("\r\n"));
    User::LeaveIfError(log.Write(line));
    User::LeaveIfError(log.Flush());
}

static void Pattern(TUint8* aData, TInt aFrame)
{
    for (TInt y = 0; y < KHeight; ++y)
    {
        TUint8* row = aData + KStride * y;
        for (TInt x = 0; x < KWidth; ++x)
        {
            const TUint8 color = (x + 16 * aFrame) & 255;
            *row++ = color;
            *row++ = (y + aFrame) & 255;
            *row++ = 255 - color;
        }
    }
}

static void MeasureL(RFile& aLog)
{
    TraceL(&aLog, _L8("allocate_rgb"));
    TAny* input = User::AllocL(KStride * KHeight);
    CleanupStack::PushL(input);
    TUint8* data = static_cast<TUint8*>(input);

    TraceL(&aLog, _L8("display_setup"));
    const TUint start = User::TickCount();
    CIndexedDisplay* display = CIndexedDisplay::NewL(TSize(KWidth, KHeight), TraceL, &aLog);
    CleanupStack::PushL(display);
    RecordL(aLog, _L8("display_setup_ticks"), User::TickCount() - start);
    User::LeaveIfError(aLog.Flush());

    TraceL(&aLog, _L8("validate_arguments"));
    const TUint span = KStride * (KHeight - 1) + 3 * KWidth;
    const TInt beforeUpload = display->Present();
    RecordL(aLog, _L8("present_without_upload_status"), beforeUpload);
    const TInt invalidSpan = display->UploadRgb24(data, span - 1, KStride);
    RecordL(aLog, _L8("upload_short_span_status"), invalidSpan);
    const TInt invalidStride = display->UploadRgb24(data, span, 3 * KWidth - 1);
    RecordL(aLog, _L8("upload_short_stride_status"), invalidStride);
    if (beforeUpload != KErrNotReady || invalidSpan != KErrArgument ||
        invalidStride != KErrArgument)
        User::Leave(KErrCorrupt);
    User::LeaveIfError(aLog.Flush());

    TUint uploadTicks = 0;
    TUint presentTicks = 0;
    TUint sampleTicks = 0;
    TInt changes = 0;
    TUint32 previous = 0;

    TraceL(&aLog, _L8("draw_frames"));
    for (TInt frame = 0; frame < KFrames; ++frame)
    {
        Pattern(data, frame);
        if (!frame)
            TraceL(&aLog, _L8("first_upload"));
        const TUint uploadStart = User::TickCount();
        User::LeaveIfError(display->UploadRgb24(data, span, KStride));
        const TUint uploadEnd = User::TickCount();
        if (!frame)
            TraceL(&aLog, _L8("first_present"));
        const TUint presentStart = User::TickCount();
        User::LeaveIfError(display->Present());
        const TUint presentEnd = User::TickCount();
        if (!frame)
            TraceL(&aLog, _L8("first_readback"));
        const TUint sampleStart = User::TickCount();
        const TUint32 pixel = display->SampleOrigin().Value();
        const TUint end = User::TickCount();
        uploadTicks += uploadEnd - uploadStart;
        presentTicks += presentEnd - presentStart;
        sampleTicks += end - sampleStart;
        if (frame && pixel != previous)
            ++changes;
        previous = pixel;
    }
    RecordL(aLog, _L8("display_frames"), KFrames);
    RecordL(aLog, _L8("display_upload_ticks"), uploadTicks);
    RecordL(aLog, _L8("display_present_ticks"), presentTicks);
    RecordL(aLog, _L8("display_readback_ticks"), sampleTicks);
    RecordL(aLog, _L8("display_pixel_changes"), changes);
    User::After(750000);
    TraceL(&aLog, _L8("display_cleanup"));
    CleanupStack::PopAndDestroy(2); // display, input
    if (!changes)
        User::Leave(KErrCorrupt);
}

static void MeasureSparseL(RFile& aLog, CIndexedDisplay& aDisplay, TUint8* aPixels,
                           volatile TInt& aZoom, TBool aPartial)
{
    const TInt frames = 48;
    aZoom = cinema::EDouble;
    const TRect rects[] = { TRect(0, 0, 80, 40), TRect(160, 160, 240, 200) };
    Mem::FillZ(aPixels, KWidth * KHeight);
    User::LeaveIfError(aDisplay.UploadIndexed(aPixels, KWidth * KHeight, KWidth));
    User::LeaveIfError(aDisplay.Present());
    aDisplay.SampleOrigin();

    RecordL(aLog, _L8("sparse_mode"), aPartial);
    User::LeaveIfError(aLog.Flush());
    const TUint partialBefore = aDisplay.PartialPresents();
    TUint upload = 0, present = 0, readback = 0;
    TInt changes = 0;
    TUint32 previous = 0;
    for (TInt frame = 0; frame < frames; ++frame)
    {
        for (TInt i = 0; i < 2; ++i)
        {
            for (TInt y = rects[i].iTl.iY; y < rects[i].iBr.iY; ++y)
                Mem::Fill(aPixels + y * KWidth + rects[i].iTl.iX,
                          rects[i].Width(), (frame * 13 + 19 * i) & 255);
        }
        const TUint before = User::TickCount();
        User::LeaveIfError(aDisplay.UploadIndexed(aPixels, KWidth * KHeight, KWidth));
        const TUint staged = User::TickCount();
        if (aPartial)
            User::LeaveIfError(aDisplay.PresentDamage(rects, 2));
        else
            User::LeaveIfError(aDisplay.Present());
        const TUint presented = User::TickCount();
        const TUint32 pixel = aDisplay.SampleOrigin().Value();
        const TUint end = User::TickCount();
        upload += staged - before;
        present += presented - staged;
        readback += end - presented;
        if (frame && previous != pixel)
            ++changes;
        previous = pixel;
    }
    RecordL(aLog, _L8("sparse_frames"), frames);
    RecordL(aLog, _L8("sparse_upload_ticks"), upload);
    RecordL(aLog, _L8("sparse_present_ticks"), present);
    RecordL(aLog, _L8("sparse_readback_ticks"), readback);
    RecordL(aLog, _L8("sparse_partial_presents"), aDisplay.PartialPresents() - partialBefore);
    RecordL(aLog, _L8("sparse_pixel_changes"), changes);
    User::LeaveIfError(aLog.Flush());
}

static void MeasureZoomFramesL(RFile& aLog)
{
    const TInt width = KWidth;
    const TInt height = KHeight;
    const TInt frames = 48;
    TUint8* pixels = static_cast<TUint8*>(User::AllocL(width * height));
    CleanupStack::PushL(static_cast<TAny*>(pixels));
    volatile TInt zoom = cinema::ENative;
    CIndexedDisplay* display = CIndexedDisplay::NewL(TSize(width, height), 0, 0, &zoom);
    CleanupStack::PushL(display);

    const TInt modes[] = { cinema::ENative, cinema::EHalf, cinema::EDouble, cinema::EFull };
    for (TInt mode = 0; mode < 4; ++mode)
    {
        zoom = modes[mode];
        RecordL(aLog, _L8("zoom_mode"), zoom);
        User::LeaveIfError(aLog.Flush());
        // Prime the zoom so one-off staging allocation is not timed.
        Mem::FillZ(pixels, width * height);
        User::LeaveIfError(display->UploadIndexed(pixels, width * height, width));
        User::LeaveIfError(display->Present());
        display->SampleOrigin();

        const TUint directBefore = display->DirectDoubleUploads();
        TUint upload = 0;
        TUint present = 0;
        TUint readback = 0;
        TInt changes = 0;
        TUint32 previous = 0;
        for (TInt frame = 0; frame < frames; ++frame)
        {
            for (TInt y = 0; y < height; ++y)
                for (TInt x = 0; x < width; ++x)
                    pixels[y * width + x] = (frame * 13 + x / 16 + y / 16) & 255;
            const TUint uploadStart = User::TickCount();
            User::LeaveIfError(display->UploadIndexed(pixels, width * height, width));
            const TUint presentStart = User::TickCount();
            User::LeaveIfError(display->Present());
            const TUint readbackStart = User::TickCount();
            const TUint32 pixel = display->SampleOrigin().Value();
            const TUint end = User::TickCount();
            upload += presentStart - uploadStart;
            present += readbackStart - presentStart;
            readback += end - readbackStart;
            if (frame && previous != pixel)
                ++changes;
            previous = pixel;
        }
        RecordL(aLog, _L8("zoom_frames"), frames);
        RecordL(aLog, _L8("zoom_upload_ticks"), upload);
        RecordL(aLog, _L8("zoom_direct_uploads"), display->DirectDoubleUploads() - directBefore);
        RecordL(aLog, _L8("zoom_present_ticks"), present);
        RecordL(aLog, _L8("zoom_readback_ticks"), readback);
        RecordL(aLog, _L8("zoom_pixel_changes"), changes);
        User::LeaveIfError(aLog.Flush());
    }
    MeasureSparseL(aLog, *display, pixels, zoom, EFalse);
    MeasureSparseL(aLog, *display, pixels, zoom, ETrue);
    CleanupStack::PopAndDestroy(2); // display, pixels
}

static void MeasureZoomL(RFile& aLog)
{
    CActiveScheduler* scheduler = new(ELeave) CActiveScheduler;
    CleanupStack::PushL(scheduler);
    CActiveScheduler::Install(scheduler);
    TRAPD(result, MeasureZoomFramesL(aLog));
    CActiveScheduler::Install(0);
    CleanupStack::PopAndDestroy(); // scheduler
    User::LeaveIfError(result);
}

static void RunL()
{
    RFs fs;
    User::LeaveIfError(fs.Connect());
    CleanupClosePushL(fs);
    RFile log;
    User::LeaveIfError(log.Replace(fs, KDisplayLog, EFileWrite));
    CleanupClosePushL(log);
    RecordL(log, _L8("display_log_version"), 4);
    TTimeIntervalMicroSeconds32 period;
    const TInt tickError = UserHal::TickPeriod(period);
    RecordL(log, _L8("tick_period_status"), tickError);
    if (tickError == KErrNone)
        RecordL(log, _L8("tick_period_us"), period.Int());
    User::LeaveIfError(log.Flush());
#ifdef CINEMA_ZOOM_ONLY
    TRAPD(result, MeasureZoomL(log));
#else
    TRAPD(result, MeasureL(log); MeasureZoomL(log));
#endif
    RecordL(log, _L8("display_status"), result);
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
