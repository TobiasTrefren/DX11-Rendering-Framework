// Color.h: the single color representation used across the framework.
//
// Internal representation: straight (non-premultiplied) float RGBA in [0, 1],
// in the same encoding as the render target (UNORM, no sRGB conversion). The
// renderer premultiplies on the GPU. Conversions to packed bytes happen only at
// the GPU/API boundary (vertex colors, Direct2D).

#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace Gfx
{
    struct HSV
    {
        float H = 0.0f; // hue in degrees [0, 360)
        float S = 0.0f; // saturation [0, 1]
        float V = 0.0f; // value/brightness [0, 1]
        float A = 1.0f; // alpha [0, 1]
    };

    struct Color
    {
        float r = 0.0f, g = 0.0f, b = 0.0f, a = 1.0f;

        constexpr Color() noexcept = default;
        constexpr Color(float r_, float g_, float b_, float a_ = 1.0f) noexcept : r(r_), g(g_), b(b_), a(a_) {}

        // ---- Construction ----------------------------------------------
        [[nodiscard]] static constexpr Color FromRGBA8(std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a = 255) noexcept
        {
            return { r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f };
        }
        // 0xRRGGBBAA, the same order as the hex string.
        [[nodiscard]] static constexpr Color FromHexValue(std::uint32_t rrggbbaa) noexcept
        {
            return FromRGBA8(static_cast<std::uint8_t>(rrggbbaa >> 24), static_cast<std::uint8_t>(rrggbbaa >> 16),
                             static_cast<std::uint8_t>(rrggbbaa >> 8), static_cast<std::uint8_t>(rrggbbaa));
        }
        // Accepts "#RGB", "#RGBA", "#RRGGBB", "#RRGGBBAA" (the '#' is optional,
        // case-insensitive). Returns nullopt for malformed input.
        [[nodiscard]] static std::optional<Color> FromHex(std::string_view hex) noexcept;
        [[nodiscard]] static Color FromHSV(const HSV& hsv) noexcept;
        [[nodiscard]] static Color FromHSV(float hDegrees, float s, float v, float a = 1.0f) noexcept { return FromHSV({ hDegrees, s, v, a }); }

        // ---- Conversion ------------------------------------------------
        [[nodiscard]] HSV ToHSV() const noexcept;
        [[nodiscard]] std::string ToHex(bool includeAlpha = true) const;
        // Byte order R,G,B,A in memory (DXGI_FORMAT_R8G8B8A8_UNORM on little-endian).
        [[nodiscard]] std::uint32_t ToRGBA8Packed() const noexcept;
        [[nodiscard]] constexpr Color Premultiplied() const noexcept { return { r * a, g * a, b * a, a }; }
        [[nodiscard]] Color Clamped() const noexcept;

        // ---- Adjustment (return new colors, never mutate) ---------------
        [[nodiscard]] constexpr Color WithAlpha(float alpha) const noexcept { return { r, g, b, alpha }; }
        // Multiplies the alpha (opacity 0..1).
        [[nodiscard]] constexpr Color WithOpacity(float opacity) const noexcept { return { r, g, b, a * opacity }; }
        // Scales HSV value; factor > 1 brightens, < 1 darkens.
        [[nodiscard]] Color AdjustBrightness(float factor) const noexcept;
        // Scales HSV saturation; 0 gives grayscale.
        [[nodiscard]] Color AdjustSaturation(float factor) const noexcept;
        // Rotates the hue by `degrees`.
        [[nodiscard]] Color ShiftHue(float degrees) const noexcept;

        // ---- Arithmetic (component-wise, used by animations) -------------
        constexpr Color operator+(const Color& o) const noexcept { return { r + o.r, g + o.g, b + o.b, a + o.a }; }
        constexpr Color operator-(const Color& o) const noexcept { return { r - o.r, g - o.g, b - o.b, a - o.a }; }
        constexpr Color operator*(const Color& o) const noexcept { return { r * o.r, g * o.g, b * o.b, a * o.a }; }
        constexpr Color operator*(float s) const noexcept { return { r * s, g * s, b * s, a * s }; }
        constexpr Color& operator+=(const Color& o) noexcept { r += o.r; g += o.g; b += o.b; a += o.a; return *this; }
        constexpr Color& operator-=(const Color& o) noexcept { r -= o.r; g -= o.g; b -= o.b; a -= o.a; return *this; }
        constexpr Color& operator*=(float s) noexcept { r *= s; g *= s; b *= s; a *= s; return *this; }
        constexpr bool operator==(const Color& o) const noexcept { return r == o.r && g == o.g && b == o.b && a == o.a; }
        constexpr bool operator!=(const Color& o) const noexcept { return !(*this == o); }
    };

    // Component-wise RGBA interpolation.
    [[nodiscard]] constexpr Color Lerp(const Color& a, const Color& b, float t) noexcept { return a + (b - a) * t; }
    // Interpolates in HSV along the shortest hue arc (no muddy midpoint between hues).
    [[nodiscard]] Color LerpHSV(const Color& a, const Color& b, float t) noexcept;
    // Porter-Duff "source over destination" on straight-alpha colors.
    [[nodiscard]] Color Blend(const Color& src, const Color& dst) noexcept;

    struct GradientStop
    {
        float Position = 0.0f; // [0, 1]
        Color Value;
    };

    // Samples a gradient given stops sorted by Position. Values outside the
    // first/last stops clamp. Returns transparent black for empty stops.
    [[nodiscard]] Color SampleGradient(std::span<const GradientStop> stops, float t) noexcept;
    // Fills `out` with evenly spaced samples (out[0] at t = 0, out[n-1] at t = 1).
    void GenerateGradient(std::span<const GradientStop> stops, std::span<Color> out) noexcept;

    // Predefined colors.
    namespace Colors
    {
        inline constexpr Color Transparent{ 0.0f, 0.0f, 0.0f, 0.0f };
        inline constexpr Color Black      { 0.0f, 0.0f, 0.0f };
        inline constexpr Color White      { 1.0f, 1.0f, 1.0f };
        inline constexpr Color Gray       { 0.5f, 0.5f, 0.5f };
        inline constexpr Color DarkGray   { 0.25f, 0.25f, 0.25f };
        inline constexpr Color LightGray  { 0.75f, 0.75f, 0.75f };
        inline constexpr Color Red        { 1.0f, 0.0f, 0.0f };
        inline constexpr Color Green      { 0.0f, 1.0f, 0.0f };
        inline constexpr Color Blue       { 0.0f, 0.0f, 1.0f };
        inline constexpr Color Yellow     { 1.0f, 1.0f, 0.0f };
        inline constexpr Color Cyan       { 0.0f, 1.0f, 1.0f };
        inline constexpr Color Magenta    { 1.0f, 0.0f, 1.0f };
        inline constexpr Color Orange     { 1.0f, 0.55f, 0.0f };
        inline constexpr Color Purple     { 0.55f, 0.25f, 0.85f };
        inline constexpr Color Pink       { 1.0f, 0.45f, 0.7f };
        inline constexpr Color Teal       { 0.0f, 0.6f, 0.6f };
        inline constexpr Color SkyBlue    { 0.35f, 0.7f, 1.0f };
        inline constexpr Color Lime       { 0.55f, 1.0f, 0.2f };
    }
}
