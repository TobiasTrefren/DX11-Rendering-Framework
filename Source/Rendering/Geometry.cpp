#include "Geometry.h"

#include <algorithm>
#include <cmath>

namespace Gfx::Geometry
{
namespace
{
    constexpr float kMiterLimit = 4.0f; // in half-thicknesses

    void PushVertex(MeshBuffers& mesh, const Vector2& p, const Vector2& uv, std::uint32_t color)
    {
        mesh.Vertices.push_back({ p, uv, color });
    }

    [[nodiscard]] std::uint32_t Base(const MeshBuffers& mesh) noexcept
    {
        return static_cast<std::uint32_t>(mesh.Vertices.size());
    }

    // Strictly inside or on the edges of triangle abc (either winding).
    [[nodiscard]] bool PointInTriangle(const Vector2& p, const Vector2& a, const Vector2& b, const Vector2& c) noexcept
    {
        const float d1 = Cross(b - a, p - a);
        const float d2 = Cross(c - b, p - b);
        const float d3 = Cross(a - c, p - c);
        const bool hasNeg = d1 < 0.0f || d2 < 0.0f || d3 < 0.0f;
        const bool hasPos = d1 > 0.0f || d2 > 0.0f || d3 > 0.0f;
        return !(hasNeg && hasPos);
    }
}

std::uint32_t SegmentsForRadius(float radius, float sweepRadians) noexcept
{
    const float sweep = std::fabs(sweepRadians);
    if (!(radius > 0.0f) || !(sweep > 0.0f))
        return 1;
    constexpr float kTolerance = 0.25f; // max distance between chord and arc, pixels
    // Chord sagitta: r * (1 - cos(theta/2)) <= tolerance.
    const float theta = radius > kTolerance ? 2.0f * std::acos(1.0f - kTolerance / radius) : kHalfPi;
    const auto segments = static_cast<std::uint32_t>(std::ceil(sweep / std::max(theta, 1e-3f)));
    const std::uint32_t minimum = sweep >= kTwoPi - 1e-4f ? 12u : 2u;
    return std::clamp(segments, minimum, 512u);
}

float SignedArea(std::span<const Vector2> points) noexcept
{
    const std::size_t n = points.size();
    if (n < 3)
        return 0.0f;
    float sum = 0.0f;
    for (std::size_t i = 0, j = n - 1; i < n; j = i++)
        sum += points[j].x * points[i].y - points[i].x * points[j].y;
    return 0.5f * sum;
}

void AddQuad(MeshBuffers& mesh, const Vector2 (&p)[4], const Vector2 (&uv)[4], const std::uint32_t (&color)[4])
{
    const std::uint32_t b = Base(mesh);
    for (int i = 0; i < 4; ++i)
        PushVertex(mesh, p[i], uv[i], color[i]);
    mesh.Indices.insert(mesh.Indices.end(), { b, b + 1, b + 2, b, b + 2, b + 3 });
}

void AddFilledRect(MeshBuffers& mesh, const Rect& r, const Vector2& uv, std::uint32_t color)
{
    AddQuad(mesh, { { r.Left(), r.Top() }, { r.Right(), r.Top() }, { r.Right(), r.Bottom() }, { r.Left(), r.Bottom() } },
            { uv, uv, uv, uv }, { color, color, color, color });
}

void AddTexturedRect(MeshBuffers& mesh, const Rect& d, const Rect& uv, std::uint32_t color)
{
    AddQuad(mesh, { { d.Left(), d.Top() }, { d.Right(), d.Top() }, { d.Right(), d.Bottom() }, { d.Left(), d.Bottom() } },
            { { uv.Left(), uv.Top() }, { uv.Right(), uv.Top() }, { uv.Right(), uv.Bottom() }, { uv.Left(), uv.Bottom() } },
            { color, color, color, color });
}

void AddTriangle(MeshBuffers& mesh, const Vector2& a, const Vector2& b, const Vector2& c, const Vector2& uv,
                 std::uint32_t color)
{
    const std::uint32_t base = Base(mesh);
    PushVertex(mesh, a, uv, color);
    PushVertex(mesh, b, uv, color);
    PushVertex(mesh, c, uv, color);
    mesh.Indices.insert(mesh.Indices.end(), { base, base + 1, base + 2 });
}

void AddLine(MeshBuffers& mesh, const Vector2& a, const Vector2& b, float thickness, const Vector2& uv,
             std::uint32_t color)
{
    const Vector2 d = b - a;
    const float len = d.Length();
    if (!(len > 1e-6f) || !(thickness > 0.0f))
        return;
    const Vector2 n = d.Perpendicular() * (0.5f * thickness / len);
    AddQuad(mesh, { a + n, b + n, b - n, a - n }, { uv, uv, uv, uv }, { color, color, color, color });
}

void AddPolyline(MeshBuffers& mesh, std::span<const Vector2> points, bool closed, float thickness,
                 const Vector2& uv, std::uint32_t color)
{
    if (!(thickness > 0.0f))
        return;

    // Drop consecutive duplicates (and a closing duplicate of the first point).
    thread_local std::vector<Vector2> pts;
    pts.clear();
    for (const Vector2& p : points)
        if (pts.empty() || DistanceSquared(pts.back(), p) > 1e-10f)
            pts.push_back(p);
    if (closed && pts.size() > 1 && DistanceSquared(pts.front(), pts.back()) <= 1e-10f)
        pts.pop_back();

    const std::size_t n = pts.size();
    if (n < 2)
        return;
    if (n == 2 && !closed)
    {
        AddLine(mesh, pts[0], pts[1], thickness, uv, color);
        return;
    }
    if (n == 2) closed = false; // a "closed" two-point line is just the segment

    const float hw = 0.5f * thickness;
    const std::uint32_t base = Base(mesh);

    // One vertex pair per point, offset along the miter direction.
    for (std::size_t i = 0; i < n; ++i)
    {
        const bool hasPrev = closed || i > 0;
        const bool hasNext = closed || i + 1 < n;
        const Vector2& p = pts[i];
        const Vector2 dIn  = hasPrev ? (p - pts[(i + n - 1) % n]).Normalized() : Vector2{};
        const Vector2 dOut = hasNext ? (pts[(i + 1) % n] - p).Normalized() : Vector2{};

        Vector2 offset;
        if (!hasPrev)      offset = dOut.Perpendicular() * hw;   // butt cap at the start
        else if (!hasNext) offset = dIn.Perpendicular() * hw;    // butt cap at the end
        else
        {
            const Vector2 nIn = dIn.Perpendicular(), nOut = dOut.Perpendicular();
            Vector2 miter = (nIn + nOut).Normalized();
            if (miter.LengthSquared() < 1e-12f)
                miter = nOut; // 180-degree turn
            const float cosHalf = Dot(miter, nOut);
            // Miter length hw / cos(half angle), clamped at sharp angles.
            const float length = cosHalf > 1.0f / kMiterLimit ? hw / cosHalf : hw * kMiterLimit;
            offset = miter * length;
        }
        PushVertex(mesh, p + offset, uv, color);
        PushVertex(mesh, p - offset, uv, color);
    }

    const std::size_t segments = closed ? n : n - 1;
    for (std::size_t s = 0; s < segments; ++s)
    {
        const std::uint32_t a = base + static_cast<std::uint32_t>(2 * s);
        const std::uint32_t b = base + static_cast<std::uint32_t>(2 * ((s + 1) % n));
        mesh.Indices.insert(mesh.Indices.end(), { a, b, b + 1, a, b + 1, a + 1 });
    }
}

void AddConvexFill(MeshBuffers& mesh, std::span<const Vector2> points, const Vector2& uv, std::uint32_t color,
                   const Vector2* center, std::uint32_t centerColor)
{
    const std::size_t n = points.size();
    if (n < 3)
        return;
    const std::uint32_t base = Base(mesh);
    if (center)
    {
        PushVertex(mesh, *center, uv, centerColor);
        for (const Vector2& p : points)
            PushVertex(mesh, p, uv, color);
        for (std::uint32_t i = 0; i < n; ++i)
            mesh.Indices.insert(mesh.Indices.end(), { base, base + 1 + i, base + 1 + static_cast<std::uint32_t>((i + 1) % n) });
        return;
    }
    for (const Vector2& p : points)
        PushVertex(mesh, p, uv, color);
    for (std::uint32_t i = 1; i + 1 < n; ++i)
        mesh.Indices.insert(mesh.Indices.end(), { base, base + i, base + i + 1 });
}

bool AddPolygonFill(MeshBuffers& mesh, std::span<const Vector2> points, const Vector2& uv, std::uint32_t color,
                    std::vector<std::uint32_t>& scratch)
{
    const std::size_t n = points.size();
    const float area = SignedArea(points);
    if (n < 3 || !(std::fabs(area) > 1e-6f))
        return false;
    const float orientation = area > 0.0f ? 1.0f : -1.0f;

    const std::uint32_t base = Base(mesh);
    for (const Vector2& p : points)
        PushVertex(mesh, p, uv, color);

    scratch.resize(n);
    for (std::uint32_t i = 0; i < n; ++i)
        scratch[i] = i;

    std::size_t remaining = n;
    std::size_t cursor = 0;
    std::size_t sinceLastEar = 0;
    while (remaining > 3)
    {
        const std::size_t ip = (cursor + remaining - 1) % remaining;
        const std::size_t in = (cursor + 1) % remaining;
        const Vector2& a = points[scratch[ip]];
        const Vector2& b = points[scratch[cursor]];
        const Vector2& c = points[scratch[in]];

        bool isEar = Cross(b - a, c - b) * orientation > 0.0f; // convex corner
        for (std::size_t k = 0; isEar && k < remaining; ++k)
        {
            if (k == ip || k == cursor || k == in)
                continue;
            const Vector2& q = points[scratch[k]];
            // Coincident vertices (e.g. bridge seams) don't block an ear.
            if (q == a || q == b || q == c)
                continue;
            isEar = !PointInTriangle(q, a, b, c);
        }

        if (isEar)
        {
            mesh.Indices.insert(mesh.Indices.end(), { base + scratch[ip], base + scratch[cursor], base + scratch[in] });
            scratch.erase(scratch.begin() + static_cast<std::ptrdiff_t>(cursor));
            --remaining;
            if (cursor >= remaining) cursor = 0;
            sinceLastEar = 0;
            continue;
        }
        cursor = (cursor + 1) % remaining;
        if (++sinceLastEar > remaining)
        {
            // No ear found in a full pass: the polygon is self-intersecting or
            // numerically degenerate. Finish with a fan so something sensible draws.
            for (std::size_t k = 1; k + 1 < remaining; ++k)
                mesh.Indices.insert(mesh.Indices.end(), { base + scratch[0], base + scratch[k], base + scratch[k + 1] });
            return true;
        }
    }
    mesh.Indices.insert(mesh.Indices.end(), { base + scratch[0], base + scratch[1], base + scratch[2] });
    return true;
}

void AppendArcPoints(std::vector<Vector2>& out, const Vector2& center, const Vector2& radii, float startAngle,
                     float sweep, std::uint32_t segments, bool includeEnd)
{
    segments = std::max(segments, 1u);
    const std::uint32_t count = includeEnd ? segments + 1 : segments;
    const float step = sweep / static_cast<float>(segments);
    for (std::uint32_t k = 0; k < count; ++k)
    {
        const float a = startAngle + step * static_cast<float>(k);
        out.push_back({ center.x + std::cos(a) * radii.x, center.y + std::sin(a) * radii.y });
    }
}

void AppendRoundedRectPoints(std::vector<Vector2>& out, const Rect& r, float radius)
{
    const float rad = std::min({ radius, r.Width * 0.5f, r.Height * 0.5f });
    if (!(rad > 0.0f))
    {
        out.push_back({ r.Left(), r.Top() });
        out.push_back({ r.Right(), r.Top() });
        out.push_back({ r.Right(), r.Bottom() });
        out.push_back({ r.Left(), r.Bottom() });
        return;
    }
    const std::uint32_t seg = SegmentsForRadius(rad, kHalfPi);
    const Vector2 radii{ rad, rad };
    // Clockwise on screen: top-left, top-right, bottom-right, bottom-left corners.
    AppendArcPoints(out, { r.Left() + rad, r.Top() + rad }, radii, kPi, kHalfPi, seg, true);
    AppendArcPoints(out, { r.Right() - rad, r.Top() + rad }, radii, -kHalfPi, kHalfPi, seg, true);
    AppendArcPoints(out, { r.Right() - rad, r.Bottom() - rad }, radii, 0.0f, kHalfPi, seg, true);
    AppendArcPoints(out, { r.Left() + rad, r.Bottom() - rad }, radii, kHalfPi, kHalfPi, seg, true);
}
}
