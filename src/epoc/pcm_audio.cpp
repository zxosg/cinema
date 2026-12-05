#include "pcm_audio.h"

namespace cinema
{
CPcmAudio::CPcmAudio(MPcmAudioObserver& aObserver)
    : CActive(EPriorityStandard), iObserver(aObserver), iBufferBytes(0),
      iOpen(EFalse), iPrepared(EFalse)
{
}

CPcmAudio* CPcmAudio::NewL(MPcmAudioObserver& aObserver)
{
    if (!CActiveScheduler::Current())
        User::Leave(KErrNotReady);
    CPcmAudio* audio = new(ELeave) CPcmAudio(aObserver);
    CleanupStack::PushL(audio);
    audio->ConstructL();
    CleanupStack::Pop();
    return audio;
}

void CPcmAudio::ConstructL()
{
    User::LeaveIfError(iSound.Open());
    iOpen = ETrue;
    TSoundCaps caps;
    iSound.Caps(caps);
    if (!(caps().iService & KCapsPlayAlawDataAvailable))
        User::Leave(KErrNotSupported);

    TSoundConfig config;
    iSound.Config(config);
    config().iAlawBufferSize = 4 * SamplesPerBuffer;
    User::LeaveIfError(iSound.SetConfig(config));
    User::LeaveIfError(iSound.PreparePlayAlawBuffer());
    iPrepared = ETrue;
    iSound.Config(config);
    iBufferBytes = config().iAlawBufferSize;
    iSound.ResetBytesPlayed();
    CActiveScheduler::Add(this);
}

CPcmAudio::~CPcmAudio()
{
    if (iPrepared)
        Stop();
    if (iOpen)
        iSound.Close();
}

TInt CPcmAudio::Submit(PcmFormat aFormat, const TDesC8& aPcm, TUint aVolume)
{
    if (IsActive())
        return KErrInUse;
    if (!aPcm.Length())
        return KErrArgument;

    iBuffer.SetLength(SamplesPerBuffer);
    unsigned int samples;
    if (!EncodeAlaw(aFormat, aPcm.Ptr(), aPcm.Length(), &iBuffer[0],
                    SamplesPerBuffer, samples, aVolume))
    {
        iBuffer.Zero();
        return KErrArgument;
    }
    iBuffer.SetLength(samples);
    iSound.PlayAlawData(iStatus, iBuffer);
    SetActive();
    return KErrNone;
}

void CPcmAudio::RunL()
{
    const TInt status = iStatus.Int();
    iObserver.BufferComplete(status, status == KErrNone ? iBuffer.Length() : 0);
}

void CPcmAudio::DoCancel()
{
    iSound.PlayCancel();
}

void CPcmAudio::Stop()
{
    Cancel();
    iSound.FlushPlayBuffer();
    iSound.ResetBytesPlayed();
}

TInt CPcmAudio::SamplesPlayed()
{
    // One A-law byte per sample on this path.
    return iSound.BytesPlayed();
}
}
