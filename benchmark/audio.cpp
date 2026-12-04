#include "pcm_audio.h"

#include <e32hal.h>
#include <f32file.h>

using namespace cinema;

_LIT(KAudioLog, "C:\\CinemaAudio.txt");

static void RecordL(RFile& aLog, const TDesC8& aKey, TInt aValue)
{
    TBuf8<96> line;
    line.Append(aKey);
    line.Append('=');
    line.AppendNum(aValue);
    line.Append(_L8("\r\n"));
    User::LeaveIfError(aLog.Write(line));
}

class CAudioProbe : public CBase, public MPcmAudioObserver
{
public:
    CAudioProbe()
        : iAudio(0), iPoll(0), iFormat(PcmSigned16LE), iGoal(0), iAccepted(0),
          iCallbacks(0), iPlayed(0), iErrors(0), iPolls(0), iLastSubmit(0),
          iMaxRequestTicks(0), iAcceptanceTicks(0), iStart(0)
    {
    }

    ~CAudioProbe()
    {
        delete iPoll;
        delete iAudio;
    }

    void RunProbeL(RFile& aLog)
    {
        RecordL(aLog, _L8("stage_open"), 1);
        User::LeaveIfError(aLog.Flush());
        iAudio = CPcmAudio::NewL(*this);
        iPoll = CPeriodic::NewL(CActive::EPriorityLow);
        RecordL(aLog, _L8("driver_buffer_bytes"), iAudio->DriverBufferBytes());

        MakeTone(PcmSigned16LE);
        const TInt odd = iAudio->Submit(PcmSigned16LE, iPcm.Left(iPcm.Length() - 1));
        RecordL(aLog, _L8("odd_pcm_status"), odd);
        if (odd != KErrArgument)
            User::Leave(KErrCorrupt);

        User::LeaveIfError(iAudio->Submit(PcmSigned16LE, iPcm));
        const TInt busy = iAudio->Submit(PcmSigned16LE, iPcm);
        RecordL(aLog, _L8("concurrent_submit_status"), busy);
        if (busy != KErrInUse)
            User::Leave(KErrCorrupt);
        RecordL(aLog, _L8("stage_cancel"), 1);
        User::LeaveIfError(aLog.Flush());
        iAudio->Stop();
        const TInt afterCancel = iAudio->SamplesPlayed();
        RecordL(aLog, _L8("played_after_cancel"), afterCancel);
        if (afterCancel != 0)
            User::Leave(KErrCorrupt);

        StreamL(aLog, PcmSigned16LE, 100);
        StreamL(aLog, PcmUnsigned8, 10);
    }

private:
    void MakeTone(PcmFormat aFormat)
    {
        // Low-amplitude 400 Hz square wave at 8 kHz.
        iPcm.Zero();
        for (TInt sample = 0; sample < CPcmAudio::SamplesPerBuffer; ++sample)
        {
            const TBool positive = sample % 20 < 10;
            if (aFormat == PcmUnsigned8)
                iPcm.Append(positive ? 129 : 127);
            else
            {
                iPcm.Append(0);
                iPcm.Append(positive ? 1 : 255);
            }
        }
    }

    void StreamL(RFile& aLog, PcmFormat aFormat, TInt aBuffers)
    {
        iFormat = aFormat;
        iGoal = aBuffers * CPcmAudio::SamplesPerBuffer;
        iAccepted = iCallbacks = iPlayed = iErrors = iPolls = 0;
        iMaxRequestTicks = iAcceptanceTicks = 0;
        MakeTone(aFormat);

        RecordL(aLog, _L8("pcm_bits"), aFormat == PcmSigned16LE ? 16 : 8);
        RecordL(aLog, _L8("target_samples"), iGoal);
        User::LeaveIfError(aLog.Flush());
        iStart = User::TickCount();
        User::LeaveIfError(Submit());
        iPoll->Start(25000, 25000, TCallBack(Poll, this));
        CActiveScheduler::Start();
        iPoll->Cancel();
        const TUint elapsed = User::TickCount() - iStart;
        iAudio->Stop();

        RecordL(aLog, _L8("accepted_samples"), iAccepted);
        RecordL(aLog, _L8("completed_buffers"), iCallbacks);
        RecordL(aLog, _L8("played_samples"), iPlayed);
        RecordL(aLog, _L8("max_request_ticks"), iMaxRequestTicks);
        RecordL(aLog, _L8("acceptance_ticks"), iAcceptanceTicks);
        RecordL(aLog, _L8("drain_ticks"), elapsed);
        RecordL(aLog, _L8("stream_status"), iErrors);
        User::LeaveIfError(aLog.Flush());
        User::LeaveIfError(iErrors);
    }

    TInt Submit()
    {
        iLastSubmit = User::TickCount();
        return iAudio->Submit(iFormat, iPcm);
    }

    void BufferComplete(TInt aStatus, TInt aSamples)
    {
        if (aStatus != KErrNone)
        {
            iErrors = aStatus;
            CActiveScheduler::Stop();
            return;
        }
        const TUint now = User::TickCount();
        const TUint requestTicks = now - iLastSubmit;
        if (requestTicks > iMaxRequestTicks)
            iMaxRequestTicks = requestTicks;
        ++iCallbacks;
        iAccepted += aSamples;
        if (iAccepted == iGoal)
            iAcceptanceTicks = now - iStart;
        else
        {
            iErrors = Submit();
            if (iErrors != KErrNone)
                CActiveScheduler::Stop();
        }
    }

    static TInt Poll(TAny* aSelf)
    {
        CAudioProbe& self = *static_cast<CAudioProbe*>(aSelf);
        const TInt played = self.iAudio->SamplesPlayed();
        if (played < self.iPlayed || played > self.iGoal)
            self.iErrors = played < 0 ? played : KErrCorrupt;
        else
            self.iPlayed = played;
        if (++self.iPolls >= 800)
            self.iErrors = KErrTimedOut;
        if (self.iErrors != KErrNone ||
            (self.iAccepted == self.iGoal && self.iPlayed == self.iGoal))
        {
            CActiveScheduler::Stop();
            return 0;
        }
        return 1;
    }

    CPcmAudio* iAudio;
    CPeriodic* iPoll;
    TBuf8<2 * CPcmAudio::SamplesPerBuffer> iPcm;
    PcmFormat iFormat;
    TInt iGoal;
    TInt iAccepted;
    TInt iCallbacks;
    TInt iPlayed;
    TInt iErrors;
    TInt iPolls;
    TUint iLastSubmit;
    TUint iMaxRequestTicks;
    TUint iAcceptanceTicks;
    TUint iStart;
};

static void ExerciseL(RFile& aLog)
{
    CAudioProbe* probe = new(ELeave) CAudioProbe;
    CleanupStack::PushL(probe);
    probe->RunProbeL(aLog);
    CleanupStack::PopAndDestroy();
}

static void RunL()
{
    RFs fs;
    User::LeaveIfError(fs.Connect());
    CleanupClosePushL(fs);
    RFile log;
    User::LeaveIfError(log.Replace(fs, KAudioLog, EFileWrite));
    CleanupClosePushL(log);
    RecordL(log, _L8("audio_log_version"), 1);
    RecordL(log, _L8("sample_rate_hz"), 8000);
    TTimeIntervalMicroSeconds32 period;
    const TInt tickError = UserHal::TickPeriod(period);
    RecordL(log, _L8("tick_period_status"), tickError);
    if (tickError == KErrNone)
        RecordL(log, _L8("tick_period_us"), period.Int());
    User::LeaveIfError(log.Flush());

    CActiveScheduler* scheduler = new(ELeave) CActiveScheduler;
    CleanupStack::PushL(scheduler);
    CActiveScheduler::Install(scheduler);
    TRAPD(result, ExerciseL(log));
    CActiveScheduler::Install(0);
    CleanupStack::PopAndDestroy();

    RecordL(log, _L8("audio_status"), result);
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
