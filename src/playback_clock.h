#ifndef CINEMA_PLAYBACK_CLOCK_H
#define CINEMA_PLAYBACK_CLOCK_H

namespace cinema
{
struct AviFormat;
// Video deadlines expressed in samples of an 8 kHz master clock. The
// remainder is carried between frames so fractional rates do not drift.
class PlaybackClock
{
public:
    enum Decision { Wait, Present, Drop };
    PlaybackClock();
    bool Reset(unsigned long rate, unsigned long scale);
    bool Reset(const AviFormat& format);
    unsigned long Deadline() const { return deadline_; }
    Decision At(unsigned long samples) const;
    bool Advance();

private:
    unsigned long Step() const;

    unsigned long deadline_, rate_, whole_, fraction_, carry_;
};
}

#endif
