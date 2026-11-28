#include "Color.h"

#include <algorithm>
#include <cmath>

namespace Gfx
{
namespace
{
    [[nodiscard]] constexpr float Sat(float v) noexcept { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

    [[nodiscard]] constexpr int HexDigit(char c) noexcept
    {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    [[nodiscard]] std::uint8_t ToByte(float v) noexcept
    {
        return static_cast<std::uint8_t>(std::lround(Sat(v) * 255.0f));
    }

    [[nodiscard]] float WrapHue(float h) noexcept
    {
        h = std::fmod(h, 360.0f);
        return h < 0.0f ? h + 360.0f : h;
    }
}

std::optional<Color> Color::FromHex(std::string_view hex) noexcept
{
    if (!hex.empty() && hex.front() == '#')
        hex.remove_prefix(1);
    if (hex.size() != 3 && hex.size() != 4 && hex.size() != 6 && hex.size() != 8)
        return std::nullopt;

    int digits[8];
    for (std::size_t i = 0; i < hex.size(); ++i)
        if ((digits[i] = HexDigit(hex[i])) < 0)
            return std::nullopt;

    std::uint8_t c[4] = { 0, 0, 0, 255 };
    if (hex.size() <= 4) // short form: each digit is doubled (#F80 -> #FF8800)
        for (std::size_t i = 0; i < hex.size(); ++i)
            c[i] = static_cast<std::uint8_t>(digits[i] * 17);
    else
        for (std::size_t i = 0; i < hex.size() / 2; ++i)
            c[i] = static_cast<std::uint8_t>(digits[2 * i] * 16 + digits[2 * i + 1]);

    return FromRGBA8(c[0], c[1], c[2], c[3]);
}

Color Color::FromHSV(const HSV& hsv) noexcept
{
    const float h = WrapHue(hsv.H) / 60.0f;
    const float s = Sat(hsv.S), v = Sat(hsv.V);
    const float c = v * s;
    const float x = c * (1.0f - std::fabs(std::fmod(h, 2.0f) - 1.0f));
    const float m = v - c;

    float r = 0, g = 0, b = 0;
    switch (static_cast<int>(h) % 6)
    {
    case 0: r = c; g = x; break;
    case 1: r = x; g = c; break;
    case 2: g = c; b = x; break;
    case 3: g = x; b = c; break;
    case 4: r = x; b = c; break;
    default: r = c; b = x; break;
    }
    return { r + m, g + m, b + m, hsv.A };
}

HSV Color::ToHSV() const noexcept
{
    const float cr = Sat(r), cg = Sat(g), cb = Sat(b);
    const float maxC = std::max({ cr, cg, cb });
    const float minC = std::min({ cr, cg, cb });
    const float delta = maxC - minC;

    HSV out;
    out.V = maxC;
    out.S = maxC > 0.0f ? delta / maxC : 0.0f;
    out.A = a;
    if (delta > 0.0f)
    {
        if (maxC == cr)      out.H = 60.0f * std::fmod((cg - cb) / delta, 6.0f);
        else if (maxC == cg) out.H = 60.0f * ((cb - cr) / delta + 2.0f);
        else                 out.H = 60.0f * ((cr - cg) / delta + 4.0f);
        out.H = WrapHue(out.H);
    }
    return out;
}

std::string Color::ToHex(bool includeAlpha) const
{
    static constexpr char kDigits[] = "0123456789ABCDEF";
    const std::uint8_t bytes[4] = { ToByte(r), ToByte(g), ToByte(b), ToByte(a) };
    std::string s = "#";
    for (int i = 0; i < (includeAlpha ? 4 : 3); ++i)
    {
        s += kDigits[bytes[i] >> 4];
        s += kDigits[bytes[i] & 0xF];
    }
    return s;
}

std::uint32_t Color::ToRGBA8Packed() const noexcept
{
    return static_cast<std::uint32_t>(ToByte(r)) | (static_cast<std::uint32_t>(ToByte(g)) << 8) |
           (static_cast<std::uint32_t>(ToByte(b)) << 16) | (static_cast<std::uint32_t>(ToByte(a)) << 24);
}

Color Color::Clamped() const noexcept { return { Sat(r), Sat(g), Sat(b), Sat(a) }; }

Color Color::AdjustBrightness(float factor) const noexcept
{
    HSV hsv = ToHSV();
    hsv.V = Sat(hsv.V * factor);
    return FromHSV(hsv);
}

Color Color::AdjustSaturation(float factor) const noexcept
{
    HSV hsv = ToHSV();
    hsv.S = Sat(hsv.S * factor);
    return FromHSV(hsv);
}

Color Color::ShiftHue(float degrees) const noexcept
{
    HSV hsv = ToHSV();
    hsv.H = WrapHue(hsv.H + degrees);
    return FromHSV(hsv);
}

Color LerpHSV(const Color& a, const Color& b, float t) noexcept
{
    HSV ha = a.ToHSV(), hb = b.ToHSV();
    // Achromatic endpoints have no meaningful hue: borrow the other one's.
    if (ha.S <= 0.0f) ha.H = hb.H;
    if (hb.S <= 0.0f) hb.H = ha.H;
    float dh = hb.H - ha.H;
    if (dh > 180.0f)  dh -= 360.0f;
    if (dh < -180.0f) dh += 360.0f;
    return Color::FromHSV(ha.H + dh * t, ha.S + (hb.S - ha.S) * t, ha.V + (hb.V - ha.V) * t, ha.A + (hb.A - ha.A) * t);
}

Color Blend(const Color& src, const Color& dst) noexcept
{
    const float outA = src.a + dst.a * (1.0f - src.a);
    if (outA <= 0.0f)
        return Colors::Transparent;
    auto ch = [&](float s, float d) { return (s * src.a + d * dst.a * (1.0f - src.a)) / outA; };
    return { ch(src.r, dst.r), ch(src.g, dst.g), ch(src.b, dst.b), outA };
}

Color SampleGradient(std::span<const GradientStop> stops, float t) noexcept
{
    if (stops.empty())
        return Colors::Transparent;
    if (t <= stops.front().Position)
        return stops.front().Value;
    for (std::size_t i = 1; i < stops.size(); ++i)
    {
        if (t <= stops[i].Position)
        {
            const float span = stops[i].Position - stops[i - 1].Position;
            const float local = span > 0.0f ? (t - stops[i - 1].Position) / span : 1.0f;
            return Lerp(stops[i - 1].Value, stops[i].Value, local);
        }
    }
    return stops.back().Value;
}

void GenerateGradient(std::span<const GradientStop> stops, std::span<Color> out) noexcept
{
    const std::size_t n = out.size();
    for (std::size_t i = 0; i < n; ++i)
        out[i] = SampleGradient(stops, n > 1 ? static_cast<float>(i) / static_cast<float>(n - 1) : 0.0f);
}
}
