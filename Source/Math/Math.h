// Math.h: scalar helpers, numeric validation, rectangles and viewports.
// Include this for the whole math vocabulary (it pulls in Vector.h and Matrix.h).

#pragma once

#include "Matrix.h"
#include "Vector.h"

#include <algorithm>
#include <cmath>

namespace Gfx
{
    inline constexpr float kPi     = 3.14159265358979323846f;
    inline constexpr float kTwoPi  = 2.0f * kPi;
    inline constexpr float kHalfPi = 0.5f * kPi;

    [[nodiscard]] constexpr float ToRadians(float degrees) noexcept { return degrees * (kPi / 180.0f); }
    [[nodiscard]] constexpr float ToDegrees(float radians) noexcept { return radians * (180.0f / kPi); }

    template <typename T>
    [[nodiscard]] constexpr T Clamp(T v, T lo, T hi) noexcept { return v < lo ? lo : (hi < v ? hi : v); }
    [[nodiscard]] constexpr float Saturate(float v) noexcept { return Clamp(v, 0.0f, 1.0f); }

    [[nodiscard]] constexpr float Lerp(float a, float b, float t) noexcept { return a + (b - a) * t; }
    // Inverse of Lerp; returns 0 when a == b.
    [[nodiscard]] constexpr float InverseLerp(float a, float b, float v) noexcept { return a != b ? (v - a) / (b - a) : 0.0f; }
    [[nodiscard]] constexpr float Remap(float v, float inMin, float inMax, float outMin, float outMax) noexcept
    {
        return Lerp(outMin, outMax, InverseLerp(inMin, inMax, v));
    }

    // Hermite smoothstep of x between edge0 and edge1 (GLSL/HLSL semantics).
    [[nodiscard]] constexpr float SmoothStep(float edge0, float edge1, float x) noexcept
    {
        const float t = Saturate(InverseLerp(edge0, edge1, x));
        return t * t * (3.0f - 2.0f * t);
    }

    // ---- Numerical validation --------------------------------------------

    [[nodiscard]] inline bool IsFinite(float v) noexcept { return std::isfinite(v); }
    [[nodiscard]] bool IsFinite(const Vector2& v) noexcept;
    [[nodiscard]] bool IsFinite(const Vector3& v) noexcept;
    [[nodiscard]] bool IsFinite(const Vector4& v) noexcept;
    [[nodiscard]] bool IsFinite(const Matrix4x4& m) noexcept;

    // Combined absolute/relative tolerance comparison. It works near zero
    // (absolute) and for large magnitudes (relative). NaN never compares equal.
    [[nodiscard]] bool NearlyEqual(float a, float b, float absEpsilon = 1e-6f, float relEpsilon = 1e-5f) noexcept;
    [[nodiscard]] bool NearlyEqual(const Vector2& a, const Vector2& b, float absEpsilon = 1e-6f, float relEpsilon = 1e-5f) noexcept;
    [[nodiscard]] bool NearlyEqual(const Vector3& a, const Vector3& b, float absEpsilon = 1e-6f, float relEpsilon = 1e-5f) noexcept;
    [[nodiscard]] bool NearlyEqual(const Matrix4x4& a, const Matrix4x4& b, float absEpsilon = 1e-5f, float relEpsilon = 1e-4f) noexcept;
    [[nodiscard]] inline bool NearlyZero(float v, float epsilon = 1e-6f) noexcept { return std::fabs(v) <= epsilon; }

    // ---- Rectangles ------------------------------------------------------

    // Axis-aligned rectangle in pixels: [X, X+Width) x [Y, Y+Height).
    struct Rect
    {
        float X = 0.0f, Y = 0.0f, Width = 0.0f, Height = 0.0f;

        [[nodiscard]] static constexpr Rect FromEdges(float left, float top, float right, float bottom) noexcept
        {
            return { left, top, right - left, bottom - top };
        }
        [[nodiscard]] constexpr float Left() const noexcept   { return X; }
        [[nodiscard]] constexpr float Top() const noexcept    { return Y; }
        [[nodiscard]] constexpr float Right() const noexcept  { return X + Width; }
        [[nodiscard]] constexpr float Bottom() const noexcept { return Y + Height; }
        [[nodiscard]] constexpr Vector2 Position() const noexcept { return { X, Y }; }
        [[nodiscard]] constexpr Vector2 Size() const noexcept { return { Width, Height }; }
        [[nodiscard]] constexpr Vector2 Center() const noexcept { return { X + Width * 0.5f, Y + Height * 0.5f }; }
        [[nodiscard]] constexpr bool IsEmpty() const noexcept { return !(Width > 0.0f) || !(Height > 0.0f); }

        [[nodiscard]] constexpr bool Contains(const Vector2& p) const noexcept
        {
            return p.x >= X && p.x < Right() && p.y >= Y && p.y < Bottom();
        }
        // Touching edges do not count as an intersection (half-open ranges).
        [[nodiscard]] constexpr bool Intersects(const Rect& o) const noexcept
        {
            return !IsEmpty() && !o.IsEmpty() && X < o.Right() && o.X < Right() && Y < o.Bottom() && o.Y < Bottom();
        }
        [[nodiscard]] constexpr Rect Inflated(float dx, float dy) const noexcept
        {
            return { X - dx, Y - dy, Width + 2.0f * dx, Height + 2.0f * dy };
        }
        constexpr bool operator==(const Rect& o) const noexcept
        {
            return X == o.X && Y == o.Y && Width == o.Width && Height == o.Height;
        }
    };

    // Overlapping area of a and b, or an empty Rect at (0,0) if they don't intersect.
    [[nodiscard]] Rect Intersection(const Rect& a, const Rect& b) noexcept;
    // Smallest rectangle containing both (empty inputs are ignored).
    [[nodiscard]] Rect Union(const Rect& a, const Rect& b) noexcept;

    // ---- Viewport --------------------------------------------------------

    // Same layout and semantics as D3D11_VIEWPORT, so Math needs no D3D
    // headers. This is the single viewport type used across the framework.
    struct Viewport
    {
        float TopLeftX = 0.0f;
        float TopLeftY = 0.0f;
        float Width    = 0.0f;
        float Height   = 0.0f;
        float MinDepth = 0.0f;
        float MaxDepth = 1.0f;

        [[nodiscard]] constexpr float AspectRatio() const noexcept { return Height > 0.0f ? Width / Height : 1.0f; }
        [[nodiscard]] constexpr Rect Bounds() const noexcept { return { TopLeftX, TopLeftY, Width, Height }; }
        [[nodiscard]] bool IsValid() const noexcept
        {
            return IsFinite(TopLeftX) && IsFinite(TopLeftY) && IsFinite(Width) && IsFinite(Height) &&
                   IsFinite(MinDepth) && IsFinite(MaxDepth) && Width > 0.0f && Height > 0.0f;
        }
        constexpr bool operator==(const Viewport& o) const noexcept
        {
            return TopLeftX == o.TopLeftX && TopLeftY == o.TopLeftY && Width == o.Width &&
                   Height == o.Height && MinDepth == o.MinDepth && MaxDepth == o.MaxDepth;
        }
    };
}
