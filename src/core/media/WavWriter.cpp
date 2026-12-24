#include "WavWriter.h"

#include <algorithm>
#include <cmath>

namespace c1202
{
namespace
{
constexpr int kBytesPerSample = 3;
constexpr std::uint32_t kHeaderBytes = 12 + 8 + 28 + 8 + 16 + 8; // RIFF, JUNK (place du ds64), fmt, data

template <typename T> void append (std::vector<char>& out, T value) // petit-boutiste
{
    for (std::size_t i = 0; i < sizeof (T); ++i)
        out.push_back ((char) ((value >> (8 * i)) & 0xff));
}
void append (std::vector<char>& out, const char (&tag)[5]) { out.insert (out.end(), tag, tag + 4); }
} // namespace

bool WavWriter::open (const std::string& path, double sampleRate, int numChannels)
{
    close();
    std::error_code ignored;
    std::filesystem::create_directories (toPath (path).parent_path(), ignored);
    file.open (toPath (path), std::ios::binary | std::ios::trunc);
    written      = 0;
    rate         = (std::uint32_t) std::lround (sampleRate);
    channelCount = numChannels;
    updateHeader();
    return file.good();
}

bool WavWriter::write (const float* const* channels, std::size_t numFrames)
{
    bytes.clear();
    for (std::size_t i = 0; i < numFrames; ++i)
        for (int c = 0; c < channelCount; ++c)
        {
            const float x    = channels[c][i];
            const auto value = (std::int32_t) std::lround (std::clamp (std::isfinite (x) ? x : 0.0f, -1.0f, 1.0f) * 8388607.0f);
            bytes.push_back ((char) (value & 0xff));
            bytes.push_back ((char) ((value >> 8) & 0xff));
            bytes.push_back ((char) ((value >> 16) & 0xff));
        }
    file.write (bytes.data(), (std::streamsize) bytes.size());
    written += numFrames;
    return file.good();
}

void WavWriter::updateHeader()
{
    if (! file.is_open())
        return;
    const std::uint64_t frameBytes = (std::uint64_t) (channelCount * kBytesPerSample), dataBytes = written * frameBytes, riffBytes = dataBytes + kHeaderBytes - 8;
    const bool large = riffBytes > 0xffffffffull;
    std::vector<char> h;
    append (h, large ? "RF64" : "RIFF");
    append (h, large ? 0xffffffffu : (std::uint32_t) riffBytes);
    append (h, "WAVE");
    append (h, large ? "ds64" : "JUNK");
    append (h, std::uint32_t { 28 });
    append (h, large ? riffBytes : 0ull);
    append (h, large ? dataBytes : 0ull);
    append (h, large ? written : 0ull);
    append (h, std::uint32_t { 0 });
    append (h, "fmt ");
    append (h, std::uint32_t { 16 });
    append (h, std::uint16_t { 1 });
    append (h, (std::uint16_t) channelCount);
    append (h, rate);
    append (h, (std::uint32_t) (rate * frameBytes));
    append (h, (std::uint16_t) frameBytes);
    append (h, (std::uint16_t) (8 * kBytesPerSample));
    append (h, "data");
    append (h, large ? 0xffffffffu : (std::uint32_t) dataBytes);

    file.seekp (0);
    file.write (h.data(), (std::streamsize) h.size());
    file.seekp (0, std::ios::end);
    file.flush();
}

void WavWriter::close()
{
    if (! file.is_open())
        return;
    if ((written * (std::uint64_t) (channelCount * kBytesPerSample)) % 2 != 0) // un bloc RIFF a une taille paire
        file.put (0);
    updateHeader();
    file.close();
}
} // namespace c1202
