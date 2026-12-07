// Host baseline. The EPOC display and sound driver are measured separately.
#include "avi.h"
#include "cinepak.h"
#include "epoc/indexed_scale.h"
#include "pcm_alaw.h"
#ifdef CINEMA_CINEPAK_PROBE
#include "cinepak_probe.h"
cinema::CinepakProbe cinema::cinepakProbe = {};
#endif

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <numeric>
#include <vector>

using namespace cinema;
typedef std::chrono::steady_clock Clock;
typedef std::vector<double> Samples;

static double Microseconds(Clock::duration elapsed)
{
    return std::chrono::duration<double, std::micro>(elapsed).count();
}

class FileSource : public AviSource
{
public:
    explicit FileSource(const char* path) : file(path, std::ios::binary | std::ios::ate)
    {
        const std::streamoff end = file.tellg();
        size = end > 0 ? end : 0;
    }

    AviOffset Size() const { return size; }
    bool Read(AviOffset offset, AviByte* bytes, unsigned int count)
    {
        file.seekg(offset);
        return static_cast<bool>(file.read(reinterpret_cast<char*>(bytes), count));
    }

private:
    std::ifstream file;
    AviOffset size;
};

#ifndef CINEMA_CINEPAK_PROBE
static void Report(const char* name, Samples& samples)
{
    if (samples.empty())
        return;
    std::sort(samples.begin(), samples.end());
    const std::size_t n = samples.size();
    std::cout << name << ',' << n << ','
              << std::accumulate(samples.begin(), samples.end(), 0.0) / n << ','
              << samples[(95 * n + 99) / 100 - 1] << ','
              << samples[(99 * n + 99) / 100 - 1] << '\n';
}

#endif

int main(int argc, char** argv)
{
    if (argc != 2)
        return 2;
    FileSource source(argv[1]);
    AviReader reader;
    const AviResult openResult = reader.Open(source);
    if (openResult != AviOk)
    {
        std::cerr << "AVI open failed, status " << openResult << '\n';
        return 3;
    }
    const AviFormat& format = reader.Format();
    const unsigned int width = format.width, height = format.height;
    if (format.codec != AviCinepak || !width || !height || width > 640 || height > 480)
        return 4;

    const AviOffset packetLimit = 256 * 1024;
    std::vector<AviByte> packet(packetLimit), frame(width * height), alaw(packetLimit);
    std::vector<unsigned short> doubled(4 * width * height / 2);
    std::vector<unsigned short> pairs(256);
    CinepakByte palette[CinepakDecoder::PaletteEntries];
    for (unsigned int i = 0; i < sizeof(palette); ++i)
        palette[i] = static_cast<CinepakByte>(i ^ (i >> 4) ^ (i >> 8));
    for (unsigned int i = 0; i < pairs.size(); ++i)
        pairs[i] = i | (i << 8);
    CinepakDecoder decoder;
    if (decoder.ResetIndexed(frame.data(), frame.size(), width, height, width,
                             palette, sizeof(palette)) != CinepakOk)
        return 4;

    Samples demux, videoRead, audioRead, decode, scale, audio;
    unsigned long videoBytes = 0, audioBytes = 0, peakVideoPacket = 0;
#ifdef CINEMA_CINEPAK_PROBE
    unsigned long repeatedFrames = 0;
#endif
    std::uint32_t checksum = 2166136261U;
    AviPacket entry;
    for (;;)
    {
        Clock::time_point start = Clock::now();
        const AviResult result = reader.Next(entry);
        const Clock::time_point next = Clock::now();
        if (result == AviEnd)
            break;
        if (result != AviOk || entry.size > packetLimit)
            return 5;
        demux.push_back(Microseconds(next - start));
        start = Clock::now();
        if (entry.size && !source.Read(entry.offset, packet.data(), entry.size))
            return 5;
        const Clock::time_point read = Clock::now();
        if (entry.kind == AviAudio)
        {
            audioBytes += entry.size;
            audioRead.push_back(Microseconds(read - start));
            unsigned int samples = 0;
            start = Clock::now();
            if (!EncodeAlaw(format.audioBits == 16 ? PcmSigned16LE : PcmUnsigned8,
                            packet.data(), entry.size, alaw.data(), alaw.size(), samples))
                return 6;
            audio.push_back(Microseconds(Clock::now() - start));
            continue;
        }

        videoBytes += entry.size;
        peakVideoPacket = std::max(peakVideoPacket, entry.size);
        videoRead.push_back(Microseconds(read - start));
        start = Clock::now();
        if (decoder.Decode(packet.data(), entry.size) != CinepakOk)
            return 7;
        decode.push_back(Microseconds(Clock::now() - start));
        decoder.ClearDamage();
#ifdef CINEMA_CINEPAK_PROBE
        if (!entry.size || (entry.size >= 10 && !packet[8] && !packet[9]))
            ++repeatedFrames;
#endif

        start = Clock::now();
        for (unsigned int y = 0; y < height; ++y)
        {
            unsigned short* row = doubled.data() + 2 * y * width;
            DoubleIndexedRow(frame.data() + y * width, row, width, pairs.data());
            std::memcpy(row + width, row, width * sizeof(*row));
        }
        scale.push_back(Microseconds(Clock::now() - start));
        // Observe the entire scaled frame outside all timed intervals.
        const unsigned char* pixels = reinterpret_cast<const unsigned char*>(doubled.data());
        for (std::size_t i = 0; i < doubled.size() * sizeof(doubled[0]); ++i)
            checksum = (checksum ^ pixels[i]) * 16777619U;
    }

    const double seconds = static_cast<double>(decode.size()) * format.videoScale / format.videoRate;
    std::cout << "width=" << width << "\nheight=" << height
              << "\nfps=" << static_cast<double>(format.videoRate) / format.videoScale
              << "\navi_bytes=" << source.Size()
              << "\nvideo_payload_bytes=" << videoBytes << "\naudio_payload_bytes=" << audioBytes
              << "\nvideo_average_bits_per_second=" << videoBytes * 8.0 / seconds
              << "\navi_bytes_per_minute=" << source.Size() * 60.0 / seconds
              << "\npeak_video_packet_bytes=" << peakVideoPacket
              << "\nindexed_checksum=" << checksum << '\n';
#ifdef CINEMA_CINEPAK_PROBE
    std::cout << "v1_blocks=" << cinepakProbe.v1 << "\nv4_blocks=" << cinepakProbe.v4
              << "\nskipped_blocks=" << cinepakProbe.skipped
              << "\nrepeated_frames=" << repeatedFrames
              << "\ncodebook_chunks=" << cinepakProbe.bookChunks
              << "\nv1_updated_entries=" << cinepakProbe.v1Entries
              << "\nv4_updated_entries=" << cinepakProbe.v4Entries
              << "\nconversion_total_us_including_clock=" << Microseconds(cinepakProbe.conversion)
              << '\n';
    const std::uint64_t totalBlocks = static_cast<std::uint64_t>(width / 4) *
        (height / 4) * decode.size();
    if (totalBlocks != cinepakProbe.v1 + cinepakProbe.v4 + cinepakProbe.skipped +
                       repeatedFrames * (width / 4) * (height / 4))
    {
        std::cerr << "Cinepak block totals do not match the frame area\n";
        return 9;
    }
#else
    std::cout << "stage,samples,mean_us,p95_us,p99_us\n";
    Report("demux_and_structural_reads", demux);
    Report("video_payload_read", videoRead);
    Report("audio_payload_read", audioRead);
    Report("decode_including_conversion", decode);
    Report("scale_2x_to_ram", scale);
    Report("pcm_to_alaw", audio);
#endif
    return decode.empty() ? 8 : 0;
}
