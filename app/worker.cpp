#include "avi_playback.h"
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

    CActiveScheduler* scheduler = new(ELeave) CActiveScheduler;
    CleanupStack::PushL(scheduler);
    CActiveScheduler::Install(scheduler);
    TPlaybackStats stats = TPlaybackStats();
    TRAPD(result, PlayAviL(input, stats, 0, 0, ETrue));
    CActiveScheduler::Install(0);
    CleanupStack::PopAndDestroy(3); // scheduler, input, fs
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
