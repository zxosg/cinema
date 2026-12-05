#ifndef CINEMA_EPOC_PCM_AUDIO_H
#define CINEMA_EPOC_PCM_AUDIO_H

#include <e32base.h>
#include <d32snd.h>

#include "pcm_alaw.h"

namespace cinema
{
class MPcmAudioObserver
{
public:
    // Called on the submitting thread. May submit the next buffer. A
    // successful callback means the driver accepted these samples.
    virtual void BufferComplete(TInt aStatus, TInt aSamples) = 0;
};

class CPcmAudio : public CActive
{
public:
    enum { SamplesPerBuffer = 800 };
    // Requires an installed active scheduler. Observer must outlive audio.
    static CPcmAudio* NewL(MPcmAudioObserver& aObserver, TUint aVolume = 100);
    ~CPcmAudio();

    // Copies and converts the caller's mono 8 kHz PCM before returning.
    // One driver request may be outstanding. Input buffer can be reused
    // immediately. The callback must not leave.
    TInt Submit(PcmFormat aFormat, const TDesC8& aPcm, TUint aVolume = 100);
    // Cancels the request, discards buffered audio and resets the clock.
    // A canceled submission does not produce an observer callback.
    void Stop();
    TInt SamplesPlayed();
    TInt VolumeCaps() { return iCaps().iVolume; }
    TInt MaxDriverVolume() { return iCaps().iMaxVolume; }
    TInt DriverVolumeStatus() const { return iVolumeStatus; }
    TInt DriverVolumeMode() const { return iVolumeMode; }
    TInt DriverVolumeValue() const { return iVolumeValue; }
    TInt DriverBufferBytes() const { return iBufferBytes; }

private:
    explicit CPcmAudio(MPcmAudioObserver& aObserver);
    void ConstructL(TUint aVolume);
    void ApplyVolume(TUint aVolume);
    void RunL();
    void DoCancel();

    MPcmAudioObserver& iObserver;
    RDevSound iSound;
    TBuf8<SamplesPerBuffer> iBuffer;
    TInt iBufferBytes;
    TSoundCaps iCaps;
    TUint iRequestedVolume;
    TInt iVolumeStatus, iVolumeMode, iVolumeValue;
    TBool iOpen;
    TBool iPrepared;
};
}

#endif
