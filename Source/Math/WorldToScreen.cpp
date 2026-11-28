// WorldToScreen.cpp
//
// Pipeline per point (it matches the D3D11 vertex stage plus the rasterizer):
//
//   1. World -> clip      clip = [x y z 1] * ViewProj        (homogeneous)
//   2. Classify w         w <= eps  => behind the eye plane, stop
//   3. Perspective divide ndc = clip.xyz / clip.w            x,y in [-1,1], z in [0,1]
//   4. Viewport transform sx = TopLeftX + (ndc.x + 1) * 0.5 * Width
//                         sy = TopLeftY + (1 - ndc.y) * 0.5 * Height   (Y flip)
//                         sd = MinDepth + ndc.z * (MaxDepth - MinDepth)
//
// Step 4 is one fused multiply-add, ndc * scale + offset, with
//   scale  = ( W/2, -H/2, MaxD-MinD, 0 )
//   offset = ( X + W/2, Y + H/2, MinD, 0 )

#include "WorldToScreen.h"

using namespace DirectX;

namespace Gfx
{
namespace
{
    struct ViewportConstants
    {
        XMVECTOR Scale;
        XMVECTOR Offset;
        float Left, Top, Right, Bottom;
        bool Valid;
    };

    [[nodiscard]] inline ViewportConstants MakeConstants(const Viewport& vp) noexcept
    {
        ViewportConstants c{};
        c.Valid = vp.IsValid();
        if (!c.Valid)
            return c;

        const float halfW = vp.Width * 0.5f;
        const float halfH = vp.Height * 0.5f;
        c.Scale  = XMVectorSet(halfW, -halfH, vp.MaxDepth - vp.MinDepth, 0.0f);
        c.Offset = XMVectorSet(vp.TopLeftX + halfW, vp.TopLeftY + halfH, vp.MinDepth, 0.0f);
        c.Left   = vp.TopLeftX;
        c.Top    = vp.TopLeftY;
        c.Right  = vp.TopLeftX + vp.Width;
        c.Bottom = vp.TopLeftY + vp.Height;
        return c;
    }

    [[nodiscard]] inline ProjectionResult ProjectOne(FXMVECTOR worldPos, FXMMATRIX viewProj,
                                                     const ViewportConstants& c) noexcept
    {
        ProjectionResult r{};
        if (!c.Valid)
            return r;

        // XMVector3Transform treats w as 1 and returns the undivided homogeneous result.
        const XMVECTOR clip = XMVector3Transform(worldPos, viewProj);
        if (XMVector4IsNaN(clip) || XMVector4IsInfinite(clip))
            return r;

        const float w = XMVectorGetW(clip);
        r.ClipW = w;

        // At/behind the eye plane: dividing by a negative w would mirror the
        // point through the centre, so divide by |w| to keep the correct side.
        if (w <= kMinClipW)
        {
            const float absW = std::max(std::fabs(w), kMinClipW);
            const XMVECTOR ndc = XMVectorScale(clip, 1.0f / absW);
            XMStoreFloat2(&r.Screen, XMVectorMultiplyAdd(ndc, c.Scale, c.Offset));
            r.Status = ProjectionStatus::BehindCamera;
            return r;
        }

        const XMVECTOR ndc = XMVectorDivide(clip, XMVectorSplatW(clip));
        XMFLOAT3 s;
        XMStoreFloat3(&s, XMVectorMultiplyAdd(ndc, c.Scale, c.Offset));
        r.Screen = { s.x, s.y };
        r.Depth  = s.z;

        const bool inRect = s.x >= c.Left && s.x <= c.Right && s.y >= c.Top && s.y <= c.Bottom;
        if (!inRect)
        {
            r.Status = ProjectionStatus::OffScreen;
            return r;
        }

        // D3D clip-space depth test 0 <= z <= w (also valid for reversed-Z).
        const float z = XMVectorGetZ(clip);
        r.Status = (z >= 0.0f && z <= w) ? ProjectionStatus::Visible : ProjectionStatus::DepthClipped;
        return r;
    }

    // Clip-space -> pixels for a point known to have w > 0.
    [[nodiscard]] inline Vector2 ClipToScreen(FXMVECTOR clip, const ViewportConstants& c) noexcept
    {
        const XMVECTOR ndc = XMVectorDivide(clip, XMVectorSplatW(clip));
        Vector2 s;
        XMStoreFloat2(&s, XMVectorMultiplyAdd(ndc, c.Scale, c.Offset));
        return s;
    }
} // namespace

ProjectionResult WorldToScreen(FXMVECTOR worldPos, FXMMATRIX viewProj, const Viewport& viewport) noexcept
{
    return ProjectOne(worldPos, viewProj, MakeConstants(viewport));
}

ProjectionResult WorldToScreen(const Vector3& worldPos, const Matrix4x4& viewProj, const Viewport& viewport) noexcept
{
    return ProjectOne(worldPos.Load(), viewProj.Load(), MakeConstants(viewport));
}

bool WorldToScreen(const Vector3& worldPos, const Matrix4x4& viewProj, const Viewport& viewport,
                   Vector2& screenOut) noexcept
{
    const ProjectionResult r = WorldToScreen(worldPos, viewProj, viewport);
    if (!r.IsVisible())
        return false;
    screenOut = r.Screen;
    return true;
}

std::size_t WorldToScreenBatch(const Vector3* positions, std::size_t count, FXMMATRIX viewProj,
                               const Viewport& viewport, ProjectionResult* results) noexcept
{
    if (!positions || !results)
        return 0;

    const ViewportConstants c = MakeConstants(viewport);
    std::size_t visible = 0;
    for (std::size_t i = 0; i < count; ++i)
    {
        results[i] = ProjectOne(positions[i].Load(), viewProj, c);
        visible += results[i].IsVisible() ? 1u : 0u;
    }
    return visible;
}

bool WorldToScreenSegment(const Vector3& a, const Vector3& b, const Matrix4x4& viewProj,
                          const Viewport& viewport, Vector2& screenA, Vector2& screenB) noexcept
{
    const ViewportConstants c = MakeConstants(viewport);
    if (!c.Valid)
        return false;

    const XMMATRIX m = viewProj.Load();
    const XMVECTOR ca = XMVector3Transform(a.Load(), m);
    const XMVECTOR cb = XMVector3Transform(b.Load(), m);
    if (XMVector4IsNaN(ca) || XMVector4IsNaN(cb) || XMVector4IsInfinite(ca) || XMVector4IsInfinite(cb))
        return false;

    XMFLOAT4 p0, p1;
    XMStoreFloat4(&p0, ca);
    XMStoreFloat4(&p1, cb);

    // Liang-Barsky in homogeneous coordinates. Each plane is a dot product
    // d(t) = d0 + t*(d1 - d0) that must stay >= 0. The planes are
    // w+x, w-x, w+y, w-y, z (D3D near) and w-z (far).
    const float d0[6] = { p0.w + p0.x, p0.w - p0.x, p0.w + p0.y, p0.w - p0.y, p0.z, p0.w - p0.z };
    const float d1[6] = { p1.w + p1.x, p1.w - p1.x, p1.w + p1.y, p1.w - p1.y, p1.z, p1.w - p1.z };

    float tEnter = 0.0f, tExit = 1.0f;
    for (int i = 0; i < 6; ++i)
    {
        if (d0[i] < 0.0f && d1[i] < 0.0f)
            return false;                       // fully outside this plane
        if (d0[i] < 0.0f)
            tEnter = std::max(tEnter, d0[i] / (d0[i] - d1[i]));
        else if (d1[i] < 0.0f)
            tExit = std::min(tExit, d0[i] / (d0[i] - d1[i]));
        if (tEnter > tExit)
            return false;
    }

    const XMVECTOR qa = XMVectorLerp(ca, cb, tEnter);
    const XMVECTOR qb = XMVectorLerp(ca, cb, tExit);
    // After clipping against the near plane (z >= 0) w is positive for any
    // perspective projection, and w == 1 for orthographic. Guard anyway.
    if (XMVectorGetW(qa) <= kMinClipW || XMVectorGetW(qb) <= kMinClipW)
        return false;

    screenA = ClipToScreen(qa, c);
    screenB = ClipToScreen(qb, c);
    return true;
}

} // namespace Gfx
