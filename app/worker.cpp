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
    TRAPD(result, PlayAviL(input, stats, PlaybackTrace, &log, reinterpret_cast<TViewOptions*>(options.Base())));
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
    Trace(log, _L8("worker_version"), 203);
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
