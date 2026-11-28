// StringUtils.h: UTF-8 <-> UTF-16 conversion and small string helpers.
//
// The framework's public APIs use UTF-8 std::string/std::string_view.
// Windows APIs need UTF-16; convert at the boundary with these functions.
// Invalid sequences are replaced (U+FFFD), never thrown.

#pragma once

#include <string>
#include <string_view>

namespace Gfx
{
    [[nodiscard]] std::wstring Utf8ToWide(std::string_view utf8);
    [[nodiscard]] std::string WideToUtf8(std::wstring_view wide);

    // Allocation-free variants for hot paths: reuse `out`'s capacity.
    void Utf8ToWide(std::string_view utf8, std::wstring& out);
    void WideToUtf8(std::wstring_view wide, std::string& out);

    // ASCII-only lowercase (sufficient for file extensions and identifiers).
    [[nodiscard]] std::string ToLowerAscii(std::string_view text);
}
