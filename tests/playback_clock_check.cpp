#include "playback_clock.h"
#include "avi.h"

using cinema::PlaybackClock;

static bool CheckRate(unsigned long rate, unsigned long scale, unsigned long frames)
{
    PlaybackClock clock;
    if (!clock.Reset(rate, scale))
        return false;
    const unsigned long perFrame = scale * 8000;
    for (unsigned long frame = 0; frame < frames; ++frame)
    {
        const unsigned long current = frame * perFrame / rate;
        const unsigned long next = (frame + 1) * perFrame / rate;
        if (clock.Deadline() != current ||
            (current && clock.At(current - 1) != PlaybackClock::Wait) ||
            clock.At(current) != PlaybackClock::Present ||
            clock.At(next - 1) != PlaybackClock::Present ||
            clock.At(next) != PlaybackClock::Drop ||
            !clock.Advance())
            return false;
    }
    return true;
}

int main()
{
    PlaybackClock clock;
    if (clock.At(0) != PlaybackClock::Wait || clock.Advance() ||
        clock.Reset(0, 1) || clock.Reset(15, 0) || clock.Reset(15, 0xffffffffUL) ||
        clock.Reset(8001, 1))
        return 1;

    if (!CheckRate(12, 1, 200000) || !CheckRate(15, 1, 200000) ||
        !CheckRate(30000, 1001, 500))
        return 2;

    if (!clock.Reset(1, 200000) || !clock.Advance() ||
        clock.Deadline() != 1600000000UL || clock.Advance() ||
        clock.Deadline() != 1600000000UL)
        return 3;

    cinema::AviFormat format = cinema::AviFormat();
    format.width = 320;
    format.height = 240;
    format.videoRate = 15;
    format.videoScale = 1;
    if (!clock.Reset(format))
        return 4;
    format.width = 316;
    format.height = 239;
    if (clock.Reset(format) || clock.At(0) != PlaybackClock::Wait)
        return 5;
    format.height = 240;
    format.videoStart = 1;
    if (clock.Reset(format))
        return 6;
    return 0;
}
