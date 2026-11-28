#include "StringUtils.h"

#include <cstdint>

namespace Gfx
{
namespace
{
    constexpr char32_t kReplacement = 0xFFFD;

    // Decodes one UTF-8 code point starting at text[i]; advances i. Rejects
    // overlong encodings, surrogates and values above U+10FFFF.
    char32_t DecodeUtf8(std::string_view text, std::size_t& i) noexcept
    {
        const auto byte = [&](std::size_t k) { return static_cast<unsigned char>(text[k]); };
        const unsigned char c = byte(i);
        if (c < 0x80) { ++i; return c; }

        int length = 0;
        char32_t cp = 0, minimum = 0;
        if ((c & 0xE0) == 0xC0)      { length = 2; cp = c & 0x1F; minimum = 0x80; }
        else if ((c & 0xF0) == 0xE0) { length = 3; cp = c & 0x0F; minimum = 0x800; }
        else if ((c & 0xF8) == 0xF0) { length = 4; cp = c & 0x07; minimum = 0x10000; }
        else { ++i; return kReplacement; }

        if (i + static_cast<std::size_t>(length) > text.size()) { i = text.size(); return kReplacement; }
        for (int k = 1; k < length; ++k)
        {
            const unsigned char cc = byte(i + static_cast<std::size_t>(k));
            if ((cc & 0xC0) != 0x80) { i += static_cast<std::size_t>(k); return kReplacement; }
            cp = (cp << 6) | (cc & 0x3F);
        }
        i += static_cast<std::size_t>(length);
        if (cp < minimum || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
            return kReplacement;
        return cp;
    }

    void AppendUtf8(std::string& out, char32_t cp)
    {
        if (cp < 0x80) out += static_cast<char>(cp);
        else if (cp < 0x800)
        {
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
        else if (cp < 0x10000)
        {
            out += static_cast<char>(0xE0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
        else
        {
            out += static_cast<char>(0xF0 | (cp >> 18));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }
}

// Implemented portably (not via MultiByteToWideChar) so the conversion is
// identical on every platform and unit-testable; wchar_t is UTF-16 on Windows.
void Utf8ToWide(std::string_view utf8, std::wstring& out)
{
    out.clear();
    for (std::size_t i = 0; i < utf8.size();)
    {
        const char32_t cp = DecodeUtf8(utf8, i);
        if constexpr (sizeof(wchar_t) == 2)
        {
            if (cp >= 0x10000)
            {
                const char32_t v = cp - 0x10000;
                out += static_cast<wchar_t>(0xD800 + (v >> 10));
                out += static_cast<wchar_t>(0xDC00 + (v & 0x3FF));
                continue;
            }
        }
        out += static_cast<wchar_t>(cp);
    }
}

void WideToUtf8(std::wstring_view wide, std::string& out)
{
    out.clear();
    for (std::size_t i = 0; i < wide.size(); ++i)
    {
        char32_t cp = static_cast<char32_t>(wide[i]);
        if constexpr (sizeof(wchar_t) == 2)
        {
            if (cp >= 0xD800 && cp <= 0xDBFF)
            {
                if (i + 1 < wide.size() && wide[i + 1] >= 0xDC00 && wide[i + 1] <= 0xDFFF)
                {
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (static_cast<char32_t>(wide[i + 1]) - 0xDC00);
                    ++i;
                }
                else cp = kReplacement;
            }
            else if (cp >= 0xDC00 && cp <= 0xDFFF) cp = kReplacement;
        }
        else if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) cp = kReplacement;
        AppendUtf8(out, cp);
    }
}

std::wstring Utf8ToWide(std::string_view utf8)
{
    std::wstring out;
    out.reserve(utf8.size());
    Utf8ToWide(utf8, out);
    return out;
}

std::string WideToUtf8(std::wstring_view wide)
{
    std::string out;
    out.reserve(wide.size());
    WideToUtf8(wide, out);
    return out;
}

std::string ToLowerAscii(std::string_view text)
{
    std::string out(text);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return out;
}
}
