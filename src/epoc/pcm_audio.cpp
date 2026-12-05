#include "pcm_audio.h"

namespace cinema
{
CPcmAudio::CPcmAudio(MPcmAudioObserver& aObserver)
    : CActive(EPriorityStandard), iObserver(aObserver), iBufferBytes(0),
      iRequestedVolume(101), iVolumeStatus(KErrNotSupported), iVolumeMode(-1), iVolumeValue(-1),
      iOpen(EFalse), iPrepared(EFalse)
{
}

CPcmAudio* CPcmAudio::NewL(MPcmAudioObserver& aObserver, TUint aVolume)
{
    if (!CActiveScheduler::Current())
        User::Leave(KErrNotReady);
    CPcmAudio* audio = new(ELeave) CPcmAudio(aObserver);
    CleanupStack::PushL(audio);
    audio->ConstructL(aVolume);
    CleanupStack::Pop();
    return audio;
}

void CPcmAudio::ConstructL(TUint aVolume)
{
    User::LeaveIfError(iSound.Open());
    iOpen = ETrue;
    iSound.Caps(iCaps);
    if (!(iCaps().iService & KCapsPlayAlawDataAvailable))
        User::Leave(KErrNotSupported);

    TSoundConfig config;
    iSound.Config(config);
    config().iAlawBufferSize = 4 * SamplesPerBuffer;
    User::LeaveIfError(iSound.SetConfig(config));
    ApplyVolume(aVolume);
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

void CPcmAudio::ApplyVolume(TUint aVolume)
{
    if (aVolume == iRequestedVolume)
        return;
    iRequestedVolume = aVolume;
    iVolumeStatus = KErrNotSupported;

    TSoundConfig config;
    iSound.Config(config);
    const TUint modes = iCaps().iVolume;
    const TInt maxVolume = iCaps().iMaxVolume;
    if ((modes & KCapsVolumeByValue) && maxVolume > 0)
    {
        config().iVolume = EVolumeByValue;
        const TInt value = maxVolume / 100 * aVolume + ((maxVolume % 100) * aVolume + 50) / 100;
        config().iVolumeValue = aVolume ? Max(1, value) : 0;
        iVolumeStatus = iSound.SetConfig(config);
    }

    if (iVolumeStatus != KErrNone)
    {
        const TSoundVolume presets[] = { EVolumeNone, EVolumeSoft, EVolumeMedium, EVolumeLoud };
        const TUint flags[] = { KCapsVolumeNone, KCapsVolumeSoft, KCapsVolumeMedium, KCapsVolumeLoud };
        TInt best = -1;
        TInt distance = 101;
        for (TInt i = aVolume ? 1 : 0; i <= (aVolume ? 3 : 0); ++i)
        {
            const TInt delta = static_cast<TInt>(aVolume) - i * 100 / 3;
            const TInt gap = delta < 0 ? -delta : delta;
            if ((modes & flags[i]) && gap < distance)
            {
                best = i;
                distance = gap;
            }
        }
        if (best >= 0)
        {
            config().iVolume = presets[best];
            iVolumeStatus = iSound.SetConfig(config);
        }
    }

    iSound.Config(config);
    iVolumeMode = config().iVolume;
    iVolumeValue = config().iVolumeValue;
}

TInt CPcmAudio::Submit(PcmFormat aFormat, const TDesC8& aPcm, TUint aVolume)
{
    if (IsActive())
        return KErrInUse;
    if (!aPcm.Length() || aVolume > 100)
        return KErrArgument;

    ApplyVolume(aVolume);
    const TUint gain = iVolumeStatus == KErrNone ? 100 : aVolume;
    iBuffer.SetLength(SamplesPerBuffer);
    unsigned int samples;
    if (!EncodeAlaw(aFormat, aPcm.Ptr(), aPcm.Length(), &iBuffer[0],
                    SamplesPerBuffer, samples, gain))
    {
        iBuffer.Zero();
        return KErrArgument;
    }
    iBuffer.SetLength(samples);
    if (!aVolume)
        Mem::Fill(&iBuffer[0], samples, KAlawSilence);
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
