#include "Math.h"

namespace Gfx
{
bool IsFinite(const Vector2& v) noexcept { return std::isfinite(v.x) && std::isfinite(v.y); }
bool IsFinite(const Vector3& v) noexcept { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
bool IsFinite(const Vector4& v) noexcept
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && std::isfinite(v.w);
}

bool IsFinite(const Matrix4x4& m) noexcept
{
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            if (!std::isfinite(m.m[r][c]))
                return false;
    return true;
}

bool NearlyEqual(float a, float b, float absEpsilon, float relEpsilon) noexcept
{
    if (a == b)
        return true; // also handles equal infinities
    const float diff = std::fabs(a - b);
    if (!std::isfinite(diff))
        return false; // NaN or opposite infinities
    if (diff <= absEpsilon)
        return true;
    return diff <= relEpsilon * std::max(std::fabs(a), std::fabs(b));
}

bool NearlyEqual(const Vector2& a, const Vector2& b, float absEpsilon, float relEpsilon) noexcept
{
    return NearlyEqual(a.x, b.x, absEpsilon, relEpsilon) && NearlyEqual(a.y, b.y, absEpsilon, relEpsilon);
}

bool NearlyEqual(const Vector3& a, const Vector3& b, float absEpsilon, float relEpsilon) noexcept
{
    return NearlyEqual(a.x, b.x, absEpsilon, relEpsilon) && NearlyEqual(a.y, b.y, absEpsilon, relEpsilon) &&
           NearlyEqual(a.z, b.z, absEpsilon, relEpsilon);
}

bool NearlyEqual(const Matrix4x4& a, const Matrix4x4& b, float absEpsilon, float relEpsilon) noexcept
{
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            if (!NearlyEqual(a.m[r][c], b.m[r][c], absEpsilon, relEpsilon))
                return false;
    return true;
}

Rect Intersection(const Rect& a, const Rect& b) noexcept
{
    if (!a.Intersects(b))
        return {};
    return Rect::FromEdges(std::max(a.Left(), b.Left()), std::max(a.Top(), b.Top()),
                           std::min(a.Right(), b.Right()), std::min(a.Bottom(), b.Bottom()));
}

Rect Union(const Rect& a, const Rect& b) noexcept
{
    if (a.IsEmpty()) return b;
    if (b.IsEmpty()) return a;
    return Rect::FromEdges(std::min(a.Left(), b.Left()), std::min(a.Top(), b.Top()),
                           std::max(a.Right(), b.Right()), std::max(a.Bottom(), b.Bottom()));
}
}
