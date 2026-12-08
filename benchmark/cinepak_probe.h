#ifndef CINEMA_CINEPAK_PROBE_H
#define CINEMA_CINEPAK_PROBE_H

#include <chrono>
#include <cstdint>

namespace cinema
{
struct CinepakProbe
{
    typedef std::chrono::steady_clock Clock;
    std::uint64_t v1, v4, skipped, bookChunks, v1Entries, v4Entries;
    Clock::duration conversion;
};

extern CinepakProbe cinepakProbe;
}

#endif
