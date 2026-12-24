// Conversions UTF-8 / UTF-16, pour les fonctions « W » de l'API Voicemeeter.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace c1202
{
inline std::string utf16ToUtf8 (std::u16string_view in)
{
    std::string out;
    for (std::size_t i = 0; i < in.size(); ++i)
    {
        std::uint32_t c = in[i];
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < in.size() && in[i + 1] >= 0xDC00 && in[i + 1] < 0xE000)
            c = 0x10000 + ((c - 0xD800) << 10) + (in[++i] - 0xDC00u);
        else if (c >= 0xD800 && c < 0xE000)
            c = 0xFFFD; // demi-paire isolée

        if (c < 0x80)
            out += (char) c;
        else if (c < 0x800)
            (out += (char) (0xC0 | (c >> 6))) += (char) (0x80 | (c & 63));
        else if (c < 0x10000)
            ((out += (char) (0xE0 | (c >> 12))) += (char) (0x80 | ((c >> 6) & 63))) += (char) (0x80 | (c & 63));
        else
            (((out += (char) (0xF0 | (c >> 18))) += (char) (0x80 | ((c >> 12) & 63))) += (char) (0x80 | ((c >> 6) & 63))) += (char) (0x80 | (c & 63));
    }
    return out;
}

inline std::u16string utf8ToUtf16 (std::string_view in)
{
    std::u16string out;
    for (std::size_t i = 0; i < in.size();)
    {
        const auto lead = (unsigned char) in[i++];
        const int extra = lead < 0x80 ? 0 : (lead >> 5) == 6 ? 1 : (lead >> 4) == 14 ? 2 : (lead >> 3) == 30 ? 3 : -1;
        std::uint32_t c = extra < 0 ? 0xFFFD : extra == 0 ? lead : lead & (0x3Fu >> extra);
        for (int k = 0; k < extra; ++k)
        {
            if (i >= in.size() || ((unsigned char) in[i] & 0xC0) != 0x80)
            {
                c = 0xFFFD;
                break;
            }
            c = (c << 6) | ((unsigned char) in[i++] & 63u);
        }
        if (c >= 0x10000 && c <= 0x10FFFF)
            (out += (char16_t) (0xD800 + ((c - 0x10000) >> 10))) += (char16_t) (0xDC00 + ((c - 0x10000) & 1023));
        else
            out += (char16_t) (c > 0xFFFF ? 0xFFFD : c);
    }
    return out;
}
} // namespace c1202
