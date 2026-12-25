// Écriture d'un WAV 24 bits. Le fichier est lisible à tout moment : l'en-tête est tenu à jour pendant
// l'écriture, une coupure de courant ne fait donc perdre que la dernière seconde. Au-delà de 4 Go il
// devient un RF64, que toutes les stations audio lisent.
#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace c1202
{
// Chemin en UTF-8, comme partout dans le projet.
inline std::filesystem::path toPath (const std::string& utf8) { return std::filesystem::path (std::u8string (utf8.begin(), utf8.end())); }
inline std::string fromPath (const std::filesystem::path& p)
{
    const auto text = p.u8string();
    return { text.begin(), text.end() };
}

class WavWriter
{
public:
    ~WavWriter() { close(); }

    bool open (const std::string& path, double sampleRate, int numChannels); // crée les dossiers manquants
    bool write (const float* const* channels, std::size_t numFrames);        // un pointeur par canal
    void updateHeader();
    void close();

    bool isOpen() const { return file.is_open(); }
    std::uint64_t frames() const noexcept { return written; }

private:
    std::ofstream file;
    std::vector<char> bytes;
    std::uint64_t written = 0;
    std::uint32_t rate = 48000;
    int channelCount = 2;
};
} // namespace c1202
