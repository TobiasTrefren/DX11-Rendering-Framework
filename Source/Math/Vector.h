// Vector.h: 2/3/4-component float vectors.
//
// Each type derives from the matching DirectXMath storage type, so it can be
// passed straight to XMLoadFloat2/3/4 and used wherever DirectXMath expects
// XMFLOAT*. Simple per-component arithmetic is constexpr scalar code, which
// the compiler auto-vectorizes. Normalization and cross products go through
// DirectXMath rather than re-implementing it.

#pragma once

#include <DirectXMath.h>
#include <cmath>

namespace Gfx
{
    struct Vector2 : DirectX::XMFLOAT2
    {
        constexpr Vector2() noexcept : XMFLOAT2(0.0f, 0.0f) {}
        constexpr Vector2(float x_, float y_) noexcept : XMFLOAT2(x_, y_) {}
        constexpr explicit Vector2(float s) noexcept : XMFLOAT2(s, s) {}
        constexpr Vector2(const DirectX::XMFLOAT2& v) noexcept : XMFLOAT2(v.x, v.y) {}

        [[nodiscard]] DirectX::XMVECTOR Load() const noexcept { return DirectX::XMLoadFloat2(this); }
        [[nodiscard]] static Vector2 Store(DirectX::FXMVECTOR v) noexcept { Vector2 r; DirectX::XMStoreFloat2(&r, v); return r; }

        constexpr Vector2 operator-() const noexcept { return { -x, -y }; }
        constexpr Vector2 operator+(const Vector2& o) const noexcept { return { x + o.x, y + o.y }; }
        constexpr Vector2 operator-(const Vector2& o) const noexcept { return { x - o.x, y - o.y }; }
        constexpr Vector2 operator*(const Vector2& o) const noexcept { return { x * o.x, y * o.y }; }
        constexpr Vector2 operator/(const Vector2& o) const noexcept { return { x / o.x, y / o.y }; }
        constexpr Vector2 operator*(float s) const noexcept { return { x * s, y * s }; }
        constexpr Vector2 operator/(float s) const noexcept { return { x / s, y / s }; }
        constexpr Vector2& operator+=(const Vector2& o) noexcept { x += o.x; y += o.y; return *this; }
        constexpr Vector2& operator-=(const Vector2& o) noexcept { x -= o.x; y -= o.y; return *this; }
        constexpr Vector2& operator*=(float s) noexcept { x *= s; y *= s; return *this; }
        constexpr Vector2& operator/=(float s) noexcept { x /= s; y /= s; return *this; }
        constexpr bool operator==(const Vector2& o) const noexcept { return x == o.x && y == o.y; }
        constexpr bool operator!=(const Vector2& o) const noexcept { return !(*this == o); }

        [[nodiscard]] constexpr float LengthSquared() const noexcept { return x * x + y * y; }
        [[nodiscard]] float Length() const noexcept { return std::sqrt(LengthSquared()); }
        // Returns the zero vector for zero-length input instead of NaN.
        [[nodiscard]] Vector2 Normalized() const noexcept
        {
            const float len = Length();
            return len > 0.0f ? Vector2{ x / len, y / len } : Vector2{};
        }
        // Counter-clockwise perpendicular in a y-down screen space this points "left" of the direction.
        [[nodiscard]] constexpr Vector2 Perpendicular() const noexcept { return { -y, x }; }
    };

    struct Vector3 : DirectX::XMFLOAT3
    {
        constexpr Vector3() noexcept : XMFLOAT3(0.0f, 0.0f, 0.0f) {}
        constexpr Vector3(float x_, float y_, float z_) noexcept : XMFLOAT3(x_, y_, z_) {}
        constexpr explicit Vector3(float s) noexcept : XMFLOAT3(s, s, s) {}
        constexpr Vector3(const DirectX::XMFLOAT3& v) noexcept : XMFLOAT3(v.x, v.y, v.z) {}

        [[nodiscard]] DirectX::XMVECTOR Load() const noexcept { return DirectX::XMLoadFloat3(this); }
        [[nodiscard]] static Vector3 Store(DirectX::FXMVECTOR v) noexcept { Vector3 r; DirectX::XMStoreFloat3(&r, v); return r; }

        constexpr Vector3 operator-() const noexcept { return { -x, -y, -z }; }
        constexpr Vector3 operator+(const Vector3& o) const noexcept { return { x + o.x, y + o.y, z + o.z }; }
        constexpr Vector3 operator-(const Vector3& o) const noexcept { return { x - o.x, y - o.y, z - o.z }; }
        constexpr Vector3 operator*(const Vector3& o) const noexcept { return { x * o.x, y * o.y, z * o.z }; }
        constexpr Vector3 operator/(const Vector3& o) const noexcept { return { x / o.x, y / o.y, z / o.z }; }
        constexpr Vector3 operator*(float s) const noexcept { return { x * s, y * s, z * s }; }
        constexpr Vector3 operator/(float s) const noexcept { return { x / s, y / s, z / s }; }
        constexpr Vector3& operator+=(const Vector3& o) noexcept { x += o.x; y += o.y; z += o.z; return *this; }
        constexpr Vector3& operator-=(const Vector3& o) noexcept { x -= o.x; y -= o.y; z -= o.z; return *this; }
        constexpr Vector3& operator*=(float s) noexcept { x *= s; y *= s; z *= s; return *this; }
        constexpr Vector3& operator/=(float s) noexcept { x /= s; y /= s; z /= s; return *this; }
        constexpr bool operator==(const Vector3& o) const noexcept { return x == o.x && y == o.y && z == o.z; }
        constexpr bool operator!=(const Vector3& o) const noexcept { return !(*this == o); }

        [[nodiscard]] constexpr float LengthSquared() const noexcept { return x * x + y * y + z * z; }
        [[nodiscard]] float Length() const noexcept { return std::sqrt(LengthSquared()); }
        [[nodiscard]] Vector3 Normalized() const noexcept
        {
            // XMVector3Normalize returns NaN-free zero for zero input only on some
            // paths, so guard explicitly.
            return LengthSquared() > 0.0f ? Store(DirectX::XMVector3Normalize(Load())) : Vector3{};
        }
    };

    struct Vector4 : DirectX::XMFLOAT4
    {
        constexpr Vector4() noexcept : XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f) {}
        constexpr Vector4(float x_, float y_, float z_, float w_) noexcept : XMFLOAT4(x_, y_, z_, w_) {}
        constexpr Vector4(const Vector3& v, float w_) noexcept : XMFLOAT4(v.x, v.y, v.z, w_) {}
        constexpr explicit Vector4(float s) noexcept : XMFLOAT4(s, s, s, s) {}
        constexpr Vector4(const DirectX::XMFLOAT4& v) noexcept : XMFLOAT4(v.x, v.y, v.z, v.w) {}

        [[nodiscard]] DirectX::XMVECTOR Load() const noexcept { return DirectX::XMLoadFloat4(this); }
        [[nodiscard]] static Vector4 Store(DirectX::FXMVECTOR v) noexcept { Vector4 r; DirectX::XMStoreFloat4(&r, v); return r; }

        constexpr Vector4 operator-() const noexcept { return { -x, -y, -z, -w }; }
        constexpr Vector4 operator+(const Vector4& o) const noexcept { return { x + o.x, y + o.y, z + o.z, w + o.w }; }
        constexpr Vector4 operator-(const Vector4& o) const noexcept { return { x - o.x, y - o.y, z - o.z, w - o.w }; }
        constexpr Vector4 operator*(const Vector4& o) const noexcept { return { x * o.x, y * o.y, z * o.z, w * o.w }; }
        constexpr Vector4 operator*(float s) const noexcept { return { x * s, y * s, z * s, w * s }; }
        constexpr Vector4 operator/(float s) const noexcept { return { x / s, y / s, z / s, w / s }; }
        constexpr Vector4& operator+=(const Vector4& o) noexcept { x += o.x; y += o.y; z += o.z; w += o.w; return *this; }
        constexpr Vector4& operator-=(const Vector4& o) noexcept { x -= o.x; y -= o.y; z -= o.z; w -= o.w; return *this; }
        constexpr Vector4& operator*=(float s) noexcept { x *= s; y *= s; z *= s; w *= s; return *this; }
        constexpr bool operator==(const Vector4& o) const noexcept { return x == o.x && y == o.y && z == o.z && w == o.w; }
        constexpr bool operator!=(const Vector4& o) const noexcept { return !(*this == o); }

        [[nodiscard]] constexpr float LengthSquared() const noexcept { return x * x + y * y + z * z + w * w; }
        [[nodiscard]] float Length() const noexcept { return std::sqrt(LengthSquared()); }
        [[nodiscard]] Vector4 Normalized() const noexcept
        {
            return LengthSquared() > 0.0f ? Store(DirectX::XMVector4Normalize(Load())) : Vector4{};
        }
        [[nodiscard]] constexpr Vector3 XYZ() const noexcept { return { x, y, z }; }
    };

    constexpr Vector2 operator*(float s, const Vector2& v) noexcept { return v * s; }
    constexpr Vector3 operator*(float s, const Vector3& v) noexcept { return v * s; }
    constexpr Vector4 operator*(float s, const Vector4& v) noexcept { return v * s; }

    [[nodiscard]] constexpr float Dot(const Vector2& a, const Vector2& b) noexcept { return a.x * b.x + a.y * b.y; }
    [[nodiscard]] constexpr float Dot(const Vector3& a, const Vector3& b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
    [[nodiscard]] constexpr float Dot(const Vector4& a, const Vector4& b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }

    // 2D cross product: z of the 3D cross product. Positive when b is
    // counter-clockwise from a in a y-up system (clockwise on screen).
    [[nodiscard]] constexpr float Cross(const Vector2& a, const Vector2& b) noexcept { return a.x * b.y - a.y * b.x; }
    [[nodiscard]] inline Vector3 Cross(const Vector3& a, const Vector3& b) noexcept
    {
        return Vector3::Store(DirectX::XMVector3Cross(a.Load(), b.Load()));
    }

    [[nodiscard]] inline float Distance(const Vector2& a, const Vector2& b) noexcept { return (b - a).Length(); }
    [[nodiscard]] inline float Distance(const Vector3& a, const Vector3& b) noexcept { return (b - a).Length(); }
    [[nodiscard]] constexpr float DistanceSquared(const Vector2& a, const Vector2& b) noexcept { return (b - a).LengthSquared(); }
    [[nodiscard]] constexpr float DistanceSquared(const Vector3& a, const Vector3& b) noexcept { return (b - a).LengthSquared(); }

    [[nodiscard]] constexpr Vector2 Lerp(const Vector2& a, const Vector2& b, float t) noexcept { return a + (b - a) * t; }
    [[nodiscard]] constexpr Vector3 Lerp(const Vector3& a, const Vector3& b, float t) noexcept { return a + (b - a) * t; }
    [[nodiscard]] constexpr Vector4 Lerp(const Vector4& a, const Vector4& b, float t) noexcept { return a + (b - a) * t; }

    [[nodiscard]] constexpr Vector2 Min(const Vector2& a, const Vector2& b) noexcept { return { a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y }; }
    [[nodiscard]] constexpr Vector2 Max(const Vector2& a, const Vector2& b) noexcept { return { a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y }; }
}
