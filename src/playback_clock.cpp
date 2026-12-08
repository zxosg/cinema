#include "playback_clock.h"
#include "avi.h"

namespace cinema
{
namespace
{
const unsigned long MaxSamples = 0x7fffffffUL;
}

PlaybackClock::PlaybackClock()
    : deadline_(0), rate_(0), whole_(0), fraction_(0), carry_(0)
{
}

bool PlaybackClock::Reset(const AviFormat& format)
{
    if (!format.width || format.width > 320 || !format.height || format.height > 240 ||
        ((format.width | format.height) & 3) || format.videoStart || format.audioStart)
        return Reset(0, 0);
    return Reset(format.videoRate, format.videoScale);
}

bool PlaybackClock::Reset(unsigned long rate, unsigned long scale)
{
    rate_ = 0;
    if (!rate || rate > 0xffffffffUL || !scale || scale > 0xffffffffUL / 8000)
        return false;
    const unsigned long numerator = scale * 8000;
    const unsigned long whole = numerator / rate;
    if (!whole || whole >= MaxSamples)
        return false;

    deadline_ = carry_ = 0;
    rate_ = rate;
    whole_ = whole;
    fraction_ = numerator % rate;
    return true;
}

unsigned long PlaybackClock::Step() const
{
    return whole_ + (carry_ >= rate_ - fraction_ ? 1 : 0);
}

PlaybackClock::Decision PlaybackClock::At(unsigned long samples) const
{
    if (!rate_ || samples < deadline_)
        return Wait;
    return samples - deadline_ >= Step() ? Drop : Present;
}

bool PlaybackClock::Advance()
{
    if (!rate_ || Step() > MaxSamples - deadline_)
        return false;
    const unsigned long step = Step();
    if (carry_ >= rate_ - fraction_)
        carry_ -= rate_ - fraction_;
    else
        carry_ += fraction_;
    deadline_ += step;
    return true;
}
}
