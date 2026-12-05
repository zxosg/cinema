#include "avi_playback.h"
#include "view_options.h"
#include <e32base.h>

using namespace cinema;

static void RunL()
{
    const TCommand selected = RProcess().CommandLine();
    if (!selected.Length())
        User::Leave(KErrArgument);

    RFs fs;
    User::LeaveIfError(fs.Connect());
    CleanupClosePushL(fs);
    RFile input;
    User::LeaveIfError(input.Open(fs, selected, EFileRead | EFileShareReadersOnly));
    CleanupClosePushL(input);

    RChunk options;
    User::LeaveIfError(options.OpenGlobal(KViewOptions, EFalse));
    CleanupClosePushL(options);
    if (options.Size() < static_cast<TInt>(sizeof(TViewOptions)))
        User::Leave(KErrCorrupt);

    CActiveScheduler* scheduler = new(ELeave) CActiveScheduler;
    CleanupStack::PushL(scheduler);
    CActiveScheduler::Install(scheduler);
    TPlaybackStats stats = TPlaybackStats();
    TRAPD(result, PlayAviL(input, stats, 0, 0, reinterpret_cast<TViewOptions*>(options.Base())));
    CActiveScheduler::Install(0);
    CleanupStack::PopAndDestroy(4); // scheduler, options, input, fs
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
